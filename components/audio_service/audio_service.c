#include "audio_service.h"

#include <inttypes.h>
#include <string.h>
#include "audio_capture.h"
#include "audio_diagnostics.h"
#include "audio_frontend.h"
#include "audio_processing.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "hardware_config.h"

#define PATCH_HOP 8000U
_Static_assert(ACOUSTICLAB_AUDIO_FRAMES % AUDIO_LIMITER_BLOCK == 0, "Limiter alignment");
_Static_assert(PATCH_HOP < AUDIO_FRONTEND_INPUT_SAMPLES, "Overlapping patches");

static struct {
    enum { IDLE, STARTING, RUNNING, FAULT } state;
    audio_capture_handle_t capture;
    bool capturing;
    audio_frontend_t *frontend;
    int32_t *window;
    float *features;
    size_t filled;
    audio_processing_t processing;
    audio_diagnostics_t diagnostics;
    audio_capture_stats_t errors;
    uint64_t patches;
    bool patch_ready;
    int64_t patch_timestamp_us;
    uint32_t crc;
    int64_t fft_max_us, step_max_us;
    esp_err_t error, cleanup_error;
} service;
static int32_t raw[ACOUSTICLAB_AUDIO_FRAMES], processed[ACOUSTICLAB_AUDIO_FRAMES];

bool audio_service_is_idle(void) { return service.state == IDLE; }

esp_err_t audio_service_exchange_patch(float **buffer, size_t capacity,
                                     uint64_t *sequence, int64_t *timestamp_us)
{
    if (!buffer || !*buffer || !sequence || !timestamp_us ||
        capacity != AUDIO_FRONTEND_OUTPUT_VALUES || *buffer == service.features)
        return ESP_ERR_INVALID_ARG;
    if (service.state != RUNNING || !service.patch_ready) return ESP_ERR_INVALID_STATE;
    float *completed = service.features;
    service.features = *buffer;
    *buffer = completed;
    *sequence = service.patches;
    *timestamp_us = service.patch_timestamp_us;
    service.patch_ready = false;
    return ESP_OK;
}

void audio_service_log(void)
{
    static const char *const states[] = {"idle", "starting", "running", "fault"};
    ESP_LOGI("audio_service", "state=%s samples=%" PRIu64 " patches=%" PRIu64
             " buffered=%zu crc=%08" PRIx32 " fft_max_us=%" PRId64 " step_max_us=%" PRId64
             " error=%s cleanup=%s", states[service.state], service.diagnostics.samples,
             service.patches, service.filled, service.crc, service.fft_max_us,
             service.step_max_us, esp_err_to_name(service.error), esp_err_to_name(service.cleanup_error));
    audio_diagnostics_log(&service.diagnostics, service.capture ? audio_capture_stats(service.capture) : service.errors);
    audio_diagnostics_memory(service.state == IDLE ? "stream_released" :
                             service.state == RUNNING ? "stream_active" : "stream_retained");
    ESP_LOGI("audio_service", "heap_ok=%u", heap_caps_check_integrity_all(true));
}

esp_err_t audio_service_stop(void)
{
    /* deinit stops first if running. Never lose a driver handle on failure. */
    if (service.capture) {
        if (service.capturing) {
            service.cleanup_error = audio_capture_stop(service.capture);
            service.errors = audio_capture_stats(service.capture);
            if (service.cleanup_error != ESP_OK) {
                service.state = FAULT;
                return service.cleanup_error;
            }
            service.capturing = false;
        }
        service.cleanup_error = audio_capture_deinit(&service.capture);
        if (service.cleanup_error != ESP_OK) {
            service.state = FAULT;
            return service.cleanup_error;
        }
    }
    audio_frontend_destroy(&service.frontend);
    heap_caps_free(service.window);
    heap_caps_free(service.features);
    service.window = NULL;
    service.features = NULL;
    service.filled = 0;
    service.patch_ready = false;
    service.cleanup_error = ESP_OK;
    service.state = IDLE;
    return ESP_OK;
}

esp_err_t audio_service_start(void)
{
    if (!audio_service_is_idle()) return ESP_ERR_INVALID_STATE;
    memset(&service, 0, sizeof(service));
    service.state = STARTING;
    audio_processing_reset(&service.processing);
    audio_diagnostics_reset(&service.diagnostics);
    audio_diagnostics_memory("stream_before");
    service.window = heap_caps_malloc(AUDIO_FRONTEND_INPUT_SAMPLES * sizeof(int32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    service.features = heap_caps_malloc(AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    esp_err_t err = service.window && service.features ? audio_frontend_create(&service.frontend) : ESP_ERR_NO_MEM;
    if (err == ESP_OK) err = audio_capture_init(&service.capture);
    if (err == ESP_OK) err = audio_capture_start(service.capture);
    service.capturing = err == ESP_OK;
    if (service.capture) service.errors = audio_capture_stats(service.capture);
    if (err != ESP_OK) {
        service.error = err;
        audio_service_stop();
        return err;
    }
    service.state = RUNNING;
    return ESP_OK;
}

esp_err_t audio_service_step(void)
{
    if (service.state != RUNNING) return ESP_ERR_INVALID_STATE;
    int64_t begin = esp_timer_get_time();
    esp_err_t err = audio_capture_read(service.capture, raw, ACOUSTICLAB_AUDIO_FRAMES);
    service.errors = audio_capture_stats(service.capture);
    if (err == ESP_OK && (service.errors.dma_overflows || service.errors.read_errors)) err = ESP_FAIL;
    audio_processing_stats_t stats;
    if (err == ESP_OK && !audio_processing_process(&service.processing, raw, processed, ACOUSTICLAB_AUDIO_FRAMES, &stats))
        err = ESP_FAIL;
    if (err == ESP_OK) {
        audio_diagnostics_add(&service.diagnostics, raw, processed, ACOUSTICLAB_AUDIO_FRAMES, &stats);
        size_t offset = 0;
        while (offset < ACOUSTICLAB_AUDIO_FRAMES) {
            size_t n = AUDIO_FRONTEND_INPUT_SAMPLES - service.filled;
            if (n > ACOUSTICLAB_AUDIO_FRAMES - offset) n = ACOUSTICLAB_AUDIO_FRAMES - offset;
            memcpy(service.window + service.filled, processed + offset, n * sizeof(int32_t));
            service.filled += n;
            offset += n;
            if (service.filled == AUDIO_FRONTEND_INPUT_SAMPLES) {
                int64_t fft_begin = esp_timer_get_time();
                err = audio_frontend_process_pcm24(service.frontend, service.window,
                    AUDIO_FRONTEND_INPUT_SAMPLES, service.features, AUDIO_FRONTEND_OUTPUT_VALUES);
                int64_t elapsed = esp_timer_get_time() - fft_begin;
                if (elapsed > service.fft_max_us) service.fft_max_us = elapsed;
                if (err != ESP_OK) break;
                service.crc = esp_rom_crc32_le(service.crc, (const uint8_t *)service.features,
                    AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float));
                ++service.patches;
                service.patch_ready = true;
                service.patch_timestamp_us = fft_begin;
                service.filled -= PATCH_HOP;
                memmove(service.window, service.window + PATCH_HOP, service.filled * sizeof(int32_t));
            }
        }
    }
    /* Include overflows during FFT: never silently bridge a discontinuity. */
    service.errors = audio_capture_stats(service.capture);
    if (err == ESP_OK && (service.errors.dma_overflows || service.errors.read_errors)) err = ESP_FAIL;
    int64_t elapsed = esp_timer_get_time() - begin;
    if (elapsed > service.step_max_us) service.step_max_us = elapsed;
    if (err != ESP_OK) { service.error = err; service.state = FAULT; }
    return err;
}
