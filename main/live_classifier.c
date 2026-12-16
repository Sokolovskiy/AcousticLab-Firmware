#include "live_classifier.h"
#include "audio_service.h"
#include "audio_frontend.h"
#include "classifier_backend_espdl.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "stage24_classes.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

extern const unsigned char stage24_model[], stage24_model_end[];
static struct {
    SemaphoreHandle_t lock, capture_done, inference_done;
    TaskHandle_t capture_task, inference_task;
    audio_classifier_t *classifier;
    bool active, stopping, result_ready;
    esp_err_t error;
    float *free_buffers[2], *pending;
    unsigned free_count;
    uint64_t sequence, skipped, inferred, result_sequence, result_replaced, cancelled, failed;
    int64_t timestamp, result_timestamp, inference_us;
    float scores[522];
    unsigned capture_stack, inference_stack;
    size_t internal_after_inference, psram_after_inference;
} live;

static void take(void) { xSemaphoreTake(live.lock, portMAX_DELAY); }
static void give(void) { xSemaphoreGive(live.lock); }

static void capture(void *argument)
{
    (void)argument;
    for (;;) {
        take();
        bool stop = live.stopping;
        give();
        if (stop) break;
        esp_err_t err = audio_service_step();
        take();
        if (err != ESP_OK) {
            live.error = err;
            live.stopping = true;
            live.result_ready = false;
            give();
            break;
        }
        bool replacing = live.pending != NULL;
        float *buffer = replacing ? live.pending : live.free_buffers[live.free_count-1];
        uint64_t sequence;
        int64_t timestamp;
        err = audio_service_exchange_patch(&buffer, AUDIO_FRONTEND_OUTPUT_VALUES, &sequence, &timestamp);
        if (err == ESP_OK) {
            if (replacing) ++live.skipped;
            else --live.free_count;
            live.pending = buffer;
            live.sequence = sequence;
            live.timestamp = timestamp;
        }
        give();
    }
    esp_err_t cleanup = audio_service_stop();
    take();
    if (cleanup != ESP_OK) live.error = cleanup;
    live.capture_stack = uxTaskGetStackHighWaterMark(NULL);
    give();
    xSemaphoreGive(live.capture_done);
    vTaskDelete(NULL);
}

static void inference(void *argument)
{
    (void)argument;
    for (;;) {
        take();
        if (live.stopping) { give(); break; }
        float *buffer = live.pending;
        uint64_t sequence = live.sequence;
        int64_t timestamp = live.timestamp;
        live.pending = NULL;
        give();
        if (!buffer) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
        int64_t begin = esp_timer_get_time();
        audio_classifier_status_t status = audio_classifier_process(live.classifier, buffer, AUDIO_FRONTEND_OUTPUT_VALUES);
        int64_t elapsed = esp_timer_get_time()-begin;
        size_t internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
        size_t psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        take();
        live.internal_after_inference = internal;
        live.psram_after_inference = psram;
        live.free_buffers[live.free_count++] = buffer;
        if (status != AUDIO_CLASSIFIER_OK) {
            ++live.failed;
            live.error = ESP_FAIL;
            live.stopping = true;
            live.result_ready = false;
        } else if (!live.stopping) {
            size_t written = 0;
            status = audio_classifier_get_result(live.classifier, live.scores, 522, &written);
            if (status == AUDIO_CLASSIFIER_OK && written == 522) {
                ++live.inferred;
                if (live.result_ready) ++live.result_replaced;
                live.result_ready = true;
                live.result_sequence = sequence;
                live.result_timestamp = timestamp;
                live.inference_us = elapsed;
            } else {
                ++live.failed;
                live.error = ESP_FAIL;
                live.stopping = true;
                live.result_ready = false;
            }
        } else ++live.cancelled;
        give();
        vTaskDelay(1);
    }
    take();
    live.inference_stack = uxTaskGetStackHighWaterMark(NULL);
    give();
    xSemaphoreGive(live.inference_done);
    vTaskDelete(NULL);
}

bool live_classifier_active(void) { return live.active; }

void live_classifier_stop(void)
{
    if (!live.active) {
        if (!audio_service_is_idle()) live.error = audio_service_stop();
        return;
    }
    take();
    live.stopping = true;
    live.result_ready = false;
    give();
    if (live.capture_task) xSemaphoreTake(live.capture_done, portMAX_DELAY);
    if (live.inference_task) xSemaphoreTake(live.inference_done, portMAX_DELAY);
    if (!live.capture_task) audio_service_stop();
    if (live.pending) ++live.cancelled;
    audio_classifier_destroy(&live.classifier);
    for (unsigned i = 0; i < live.free_count; ++i) heap_caps_free(live.free_buffers[i]);
    heap_caps_free(live.pending);
    live.pending = NULL;
    live.free_count = 0;
    live.capture_task = live.inference_task = NULL;
    live.active = false;
    vSemaphoreDelete(live.lock);
    vSemaphoreDelete(live.capture_done);
    vSemaphoreDelete(live.inference_done);
    live.lock = live.capture_done = live.inference_done = NULL;
    printf("CLASSIFY STOP error=%s capture_stack=%u inference_stack=%u\n", esp_err_to_name(live.error), live.capture_stack, live.inference_stack);
    printf("CLASSIFY TOTAL windows=%" PRIu64 " inferred=%" PRIu64 " replaced=%" PRIu64 " cancelled=%" PRIu64 " failed=%" PRIu64 " result_replaced=%" PRIu64 "\n",
        live.sequence, live.inferred, live.skipped, live.cancelled, live.failed, live.result_replaced);
    audio_service_log();
}

esp_err_t live_classifier_start(void)
{
    if (live.active || !audio_service_is_idle()) return ESP_ERR_INVALID_STATE;
    memset(&live, 0, sizeof(live));
    live.lock = xSemaphoreCreateMutex();
    live.capture_done = xSemaphoreCreateBinary();
    live.inference_done = xSemaphoreCreateBinary();
    if (!live.lock || !live.capture_done || !live.inference_done) {
        if (live.lock) vSemaphoreDelete(live.lock);
        if (live.capture_done) vSemaphoreDelete(live.capture_done);
        if (live.inference_done) vSemaphoreDelete(live.inference_done);
        return ESP_ERR_NO_MEM;
    }
    live.active = true;
    audio_classifier_config_t config = {6144, 522};
    classifier_backend_espdl_config_t backend = {stage24_model, (size_t)(stage24_model_end-stage24_model), ACOUSTICLAB_CLASSIFIER_INTERNAL_BYTES, false};
    audio_classifier_status_t created = audio_classifier_create(&config, classifier_backend_espdl(), &backend, &live.classifier);
    if (created != AUDIO_CLASSIFIER_OK)
        live.error = created == AUDIO_CLASSIFIER_NO_MEM ? ESP_ERR_NO_MEM : ESP_FAIL;
    for (unsigned i = 0; i < 2 && live.error == ESP_OK; ++i) {
        float *p = heap_caps_malloc(AUDIO_FRONTEND_OUTPUT_VALUES*sizeof(float), MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        if (!p) live.error = ESP_ERR_NO_MEM;
        else live.free_buffers[live.free_count++] = p;
    }
    if (live.error == ESP_OK) live.error = audio_service_start();
    esp_err_t error = live.error;
    if (error == ESP_OK && xTaskCreatePinnedToCore(inference, "classifier", ACOUSTICLAB_LIVE_STACK_BYTES, NULL, 5, &live.inference_task, ACOUSTICLAB_INFERENCE_CORE) != pdPASS)
        error = ESP_ERR_NO_MEM;
    if (error == ESP_OK && xTaskCreatePinnedToCore(capture, "microphone", ACOUSTICLAB_LIVE_STACK_BYTES, NULL, 6, &live.capture_task, ACOUSTICLAB_CAPTURE_CORE) != pdPASS)
        error = ESP_ERR_NO_MEM;
    if (error != ESP_OK) { take(); live.error = error; give(); }
    if (error != ESP_OK) live_classifier_stop();
    else printf("CLASSIFY START\n");
    return error;
}

void live_classifier_status(void)
{
    if (!live.active) { printf("CLASSIFY STATUS active=0 error=%s\n", esp_err_to_name(live.error)); return; }
    take();
    bool stopping = live.stopping;
    uint64_t sequence = live.sequence, inferred = live.inferred, skipped = live.skipped;
    esp_err_t error = live.error;
    size_t internal = live.internal_after_inference, psram = live.psram_after_inference;
    give();
    printf("CLASSIFY STATUS active=1 stopping=%u windows=%" PRIu64 " inferred=%" PRIu64 " replaced=%" PRIu64 " error=%s after_inference_internal=%zu after_inference_psram=%zu\n",
        stopping, sequence, inferred, skipped, esp_err_to_name(error), internal, psram);
}

void live_classifier_poll(void)
{
    if (!live.active) return;
    float scores[522];
    take();
    bool stop = live.stopping, ready = live.result_ready;
    uint64_t sequence = live.result_sequence;
    int64_t age = esp_timer_get_time()-live.result_timestamp, elapsed = live.inference_us;
    if (ready && !stop) memcpy(scores, live.scores, sizeof(scores));
    live.result_ready = false;
    give();
    if (stop) { live_classifier_stop(); return; }
    if (!ready) return;
    int indices[5] = {-1,-1,-1,-1,-1};
    for (int i = 0; i < 522; ++i) {
        for (int rank = 0; rank < 5; ++rank) {
            if (indices[rank] < 0 || scores[i] > scores[indices[rank]]) {
                for (int j = 4; j > rank; --j) indices[j] = indices[j-1];
                indices[rank] = i;
                break;
            }
        }
    }
    for (int rank = 0; rank < 5; ++rank) printf("TOP5 rank=%d index=%d name=%s score=%.8f window=%" PRIu64 " inference_us=%" PRId64 " age_us=%" PRId64 "\n",
        rank+1, indices[rank], stage24_classes[indices[rank]], scores[indices[rank]], sequence, elapsed, age);
}
