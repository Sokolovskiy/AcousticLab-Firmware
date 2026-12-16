#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "audio_capture.h"
#include "audio_diagnostics.h"
#include "audio_frontend.h"
#include "audio_processing.h"
#include "audio_service.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "hardware_config.h"
#include "system_info.h"
#include "live_classifier.h"

static int32_t raw_block[ACOUSTICLAB_AUDIO_FRAMES];
static int32_t processed_block[ACOUSTICLAB_AUDIO_FRAMES];
#define FRONTEND_PATCH_HOP 8000U
_Static_assert(ACOUSTICLAB_AUDIO_FRAMES % AUDIO_LIMITER_BLOCK == 0, "Aligned limiter blocks required");

static void stream(void)
{
    esp_err_t err = audio_service_start();
    audio_service_log();
    if (err == ESP_OK) {
        ESP_LOGI("app", "Streaming; S stops, ? reports status");
        uint32_t blocks = 0;
        for (;;) {
            uint8_t command;
            if (uart_read_bytes(UART_NUM_0, &command, 1, 0) == 1) {
                if (command == 'S') break;
                if (command == '?') audio_service_log();
            }
            err = audio_service_step();
            if (err != ESP_OK) break;
            /* Five-second heartbeat, bounded output at the diagnostic baud. */
            if (++blocks % 320 == 0) audio_service_log();
        }
    }
    esp_err_t cleanup = audio_service_stop();
    audio_service_log();
    ESP_LOGI("app", "Stream complete status=%s cleanup=%s", esp_err_to_name(err), esp_err_to_name(cleanup));
    ESP_LOGI("app", "Audio ready");
}

static void dump(const int32_t *recording, uint32_t count, uint32_t requested,
                 audio_capture_stats_t errors, uint32_t reason)
{
    /* AUD5 v1: eight LE32 words, raw then processed signed PCM24-in-LE32,
     * CRC32 of header+payload. No logging while the binary frame is sent. */
    uint32_t header[] = {0x35445541, 1, count, ACOUSTICLAB_AUDIO_RATE_HZ,
                         errors.dma_overflows, errors.read_errors, reason, requested};
    uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)header, sizeof(header));
    crc = esp_rom_crc32_le(crc, (const uint8_t *)recording, count * 8);
    uart_write_bytes(UART_NUM_0, header, sizeof(header));
    if (count) uart_write_bytes(UART_NUM_0, recording, count * 8);
    uart_write_bytes(UART_NUM_0, &crc, sizeof(crc));
    uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(1000));
}

void app_main(void)
{
    if (system_info_log() != ESP_OK) return;
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 2048, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(1000)));
    ESP_ERROR_CHECK(uart_set_baudrate(UART_NUM_0, ACOUSTICLAB_DIAGNOSTIC_BAUD));
    audio_diagnostics_memory("idle");
    ESP_LOGI("app", "Audio ready; STREAM, STATUS, STOP, START <frames>, S during capture, DUMP after capture; baud=%u",
             ACOUSTICLAB_DIAGNOSTIC_BAUD);
    for (;;) {
        char line[48];
        size_t length = 0;
        bool too_long = false;
        for (;;) {
            uint8_t byte;
            live_classifier_poll();
            if (uart_read_bytes(UART_NUM_0, &byte, 1, pdMS_TO_TICKS(100)) != 1) continue;
            if (byte == '\n') break;
            if (length + 1 < sizeof(line)) line[length++] = (char)byte;
            else too_long = true;
        }
        line[length] = 0;
        if (!too_long && !strcmp(line, "CLASSIFY START")) {
            ESP_LOGI("app", "Classifier start: %s", esp_err_to_name(live_classifier_start()));
            continue;
        }
        if (!too_long && !strcmp(line, "CLASSIFY STOP")) { live_classifier_stop(); continue; }
        if (!too_long && !strcmp(line, "CLASSIFY STATUS")) {
            live_classifier_status();
            audio_diagnostics_memory("classify_status");
            continue;
        }
        if (live_classifier_active()) {
            ESP_LOGW("app", "Stop classification before diagnostics");
            continue;
        }
        if (!too_long && !strcmp(line, "STATUS")) { audio_service_log(); continue; }
        if (!too_long && !strcmp(line, "STOP")) {
            esp_err_t cleanup = audio_service_stop();
            ESP_LOGI("app", "Service stop: %s", esp_err_to_name(cleanup));
            audio_service_log();
            continue;
        }
        if (!audio_service_is_idle()) {
            ESP_LOGE("app", "Service cleanup pending; use STOP before starting audio");
            continue;
        }
        if (!too_long && !strcmp(line, "STREAM")) { stream(); continue; }
        uint32_t requested = 0;
        char extra;
        if (too_long || sscanf(line, "START %" SCNu32 " %c", &requested, &extra) != 1 || !requested ||
            requested > ACOUSTICLAB_AUDIO_RATE_HZ * ACOUSTICLAB_AUDIO_MAX_SECONDS) {
            ESP_LOGW("app", "Expected START with 1..%u frames",
                     ACOUSTICLAB_AUDIO_RATE_HZ * ACOUSTICLAB_AUDIO_MAX_SECONDS);
            continue;
        }
        audio_diagnostics_memory("before");
        int32_t *recording = heap_caps_malloc((size_t)requested * 8, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!recording) { ESP_LOGE("app", "Recording allocation failed"); continue; }
        audio_capture_handle_t capture = NULL;
        audio_frontend_t *frontend = NULL;
        float *features = heap_caps_malloc(AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float),
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        esp_err_t err = features ? audio_frontend_create(&frontend) : ESP_ERR_NO_MEM;
        if (err == ESP_OK) err = audio_capture_init(&capture);
        if (err != ESP_OK) {
            ESP_LOGE("app", "Pipeline init failed: %s", esp_err_to_name(err));
            audio_frontend_destroy(&frontend);
            heap_caps_free(features);
            heap_caps_free(recording);
            continue;
        }
        audio_processing_t processing;
        audio_processing_reset(&processing);
        audio_diagnostics_t diagnostics;
        audio_diagnostics_reset(&diagnostics);
        uint32_t count = 0, reason = 0;
        err = audio_capture_start(capture);
        audio_diagnostics_memory("active");
        if (err != ESP_OK) reason = 2;
        while (err == ESP_OK && count < requested) {
            uint8_t stop;
            if (uart_read_bytes(UART_NUM_0, &stop, 1, 0) == 1 && stop == 'S') { reason = 1; break; }
            size_t n = requested - count;
            if (n > ACOUSTICLAB_AUDIO_FRAMES) n = ACOUSTICLAB_AUDIO_FRAMES;
            err = audio_capture_read(capture, raw_block, n);
            if (err != ESP_OK) { reason = 2; break; }
            audio_processing_stats_t stats;
            if (!audio_processing_process(&processing, raw_block, processed_block, n, &stats)) {
                reason = 3; break;
            }
            audio_diagnostics_add(&diagnostics, raw_block, processed_block, n, &stats);
            memcpy(recording + count, raw_block, n * sizeof(int32_t));
            memcpy(recording + requested + count, processed_block, n * sizeof(int32_t));
            count += n;
        }
        esp_err_t stop_err = audio_capture_stop(capture);
        if (stop_err != ESP_OK && err == ESP_OK) { err = stop_err; reason = 2; }
        audio_capture_stats_t errors = audio_capture_stats(capture);
        if (errors.dma_overflows || errors.read_errors) reason = 2;
        audio_diagnostics_log(&diagnostics, errors);
        esp_err_t cleanup_err = audio_capture_deinit(&capture);
        if (cleanup_err != ESP_OK) {
            ESP_LOGE("app", "Capture cleanup failed: %s", esp_err_to_name(cleanup_err));
            heap_caps_free(recording);
            audio_frontend_destroy(&frontend);
            heap_caps_free(features);
            return;
        }
        if (err != ESP_OK) ESP_LOGE("app", "Capture failed: %s", esp_err_to_name(err));
        audio_diagnostics_memory("stopped");
        /* Batch validation: I2S is stopped before FFT; no scheduling claims.
         * Only complete patches, hop 8000; partial tails are never padded. */
        uint32_t patches = 0, feature_crc = 0;
        if (!reason) {
            for (uint32_t offset = 0; offset + AUDIO_FRONTEND_INPUT_SAMPLES <= count;
                 offset += FRONTEND_PATCH_HOP) {
                err = audio_frontend_process_pcm24(frontend, recording + requested + offset,
                    AUDIO_FRONTEND_INPUT_SAMPLES, features, AUDIO_FRONTEND_OUTPUT_VALUES);
                if (err != ESP_OK) { reason = 4; break; }
                feature_crc = esp_rom_crc32_le(feature_crc, (const uint8_t *)features,
                    AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float));
                ++patches;
            }
        }
        ESP_LOGI("app", "Frontend patches=%" PRIu32 " hop=%u crc=%08" PRIx32 " status=%s",
                 patches, FRONTEND_PATCH_HOP, feature_crc, esp_err_to_name(err));
        audio_frontend_destroy(&frontend);
        heap_caps_free(features);
        audio_diagnostics_memory("frontend_released");
        if (count < requested) memmove(recording + count, recording + requested, count * sizeof(int32_t));
        ESP_LOGI("app", "Capture complete frames=%" PRIu32 " reason=%" PRIu32 "; send DUMP or DISCARD", count, reason);
        /* Bound the retained recording lifetime even if the host disappears. */
        char command[8] = {0};
        size_t used = 0;
        for (unsigned attempts = 0; attempts < 300; ++attempts) {
            uint8_t byte;
            if (uart_read_bytes(UART_NUM_0, &byte, 1, pdMS_TO_TICKS(100)) != 1) continue;
            if (byte == '\n') break;
            if (used + 1 < sizeof(command)) command[used++] = (char)byte;
        }
        if (!strcmp(command, "DUMP")) dump(recording, count, requested, errors, reason);
        heap_caps_free(recording);
        audio_diagnostics_memory("released");
        ESP_LOGI("app", "Audio ready");
    }
}
