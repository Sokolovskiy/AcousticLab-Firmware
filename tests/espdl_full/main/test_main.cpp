#include "classifier_backend_espdl.h"
#include "fixture.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <initializer_list>
#ifdef NDEBUG
#error "Stage 22 harness requires enabled assertions"
#endif

extern const unsigned char stage22_model[], stage22_model_end[];
extern const int16_t stage22_inputs[];
static float input[6144];
alignas(16) static const unsigned char invalid_model[16] = {};

static void memory(const char *phase, int cycle)
{
    printf("MEM {\"phase\":\"%s\",\"cycle\":%d,\"internal_free\":%u,\"internal_largest\":%u,\"internal_min\":%u,"
           "\"psram_free\":%u,\"psram_largest\":%u,\"psram_min\":%u}\n", phase, cycle,
        unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
}

extern "C" void app_main(void)
{
    uart_config_t uart = {};
    uart.baud_rate = 921600;
    uart.data_bits = UART_DATA_8_BITS;
    uart.parity = UART_PARITY_DISABLE;
    uart.stop_bits = UART_STOP_BITS_1;
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_0, &uart));
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 256, 0, 0, nullptr, 0));
    printf("READY stage22\n");
    uint8_t command = 0;
    while (command != 'T') uart_read_bytes(UART_NUM_0, &command, 1, portMAX_DELAY);
    classifier_backend_espdl_config_t args = {
        stage22_model, size_t(stage22_model_end - stage22_model), 128 * 1024, false};
    const auto *backend = classifier_backend_espdl();
    audio_classifier_config_t config = {6144, 521};
    audio_classifier_t *handle = nullptr;
    memory("baseline", -1);
    assert(audio_classifier_create(&config, backend, nullptr, &handle) == AUDIO_CLASSIFIER_BACKEND_ERROR);
    assert(!handle);
    auto invalid_args = args;
    invalid_args.model_data = invalid_model;
    invalid_args.model_size = sizeof(invalid_model);
    assert(audio_classifier_create(&config, backend, &invalid_args, &handle) == AUDIO_CLASSIFIER_BACKEND_ERROR);
    assert(!handle);
    invalid_args = args;
    invalid_args.internal_ram_budget = -1;
    assert(audio_classifier_create(&config, backend, &invalid_args, &handle) == AUDIO_CLASSIFIER_BACKEND_ERROR);
    assert(!handle);
    // Both mismatches exercise destruction after the real model was built.
    for (auto bad : {audio_classifier_config_t{6143, 521}, audio_classifier_config_t{6144, 522}}) {
        assert(audio_classifier_create(&bad, backend, &args, &handle) == AUDIO_CLASSIFIER_BACKEND_ERROR);
        assert(!handle);
    }
    memory("after_rejected", -1);
    const size_t baseline_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const size_t baseline_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    size_t stable_internal = 0, stable_psram = 0;
    int64_t total_us = 0;
    int max_desktop_lsb = 0;
    for (int cycle = 0; cycle < 3; ++cycle) {
        assert(audio_classifier_create(&config, backend, &args, &handle) == AUDIO_CLASSIFIER_OK);
        memory("created", cycle);
        float scores[522] = {};
        size_t written = 99;
        assert(audio_classifier_get_result(handle, scores, 521, &written) == AUDIO_CLASSIFIER_INVALID_STATE);
        assert(written == 0);
        size_t warmed_internal = 0, warmed_psram = 0;
        for (int repeat = 0; repeat < 5; ++repeat) {
            for (int sample = 0; sample < 8; ++sample) {
                for (int i = 0; i < 6144; ++i) input[i] = stage22_inputs[sample * 6144 + i] * 0x1p-12f;
                int64_t start = esp_timer_get_time();
                assert(audio_classifier_process(handle, input, 6144) == AUDIO_CLASSIFIER_OK);
                int64_t elapsed = esp_timer_get_time() - start;
                total_us += elapsed;
                printf("TIME {\"cycle\":%d,\"repeat\":%d,\"sample\":%d,\"us\":%lld}\n", cycle, repeat, sample, elapsed);
                scores[521] = 123;
                assert(audio_classifier_get_result(handle, scores, 522, &written) == AUDIO_CLASSIFIER_OK);
                assert(written == 521 && scores[521] == 123);
                for (int j = 0; j < 521; ++j) {
                    assert(scores[j] == expected[sample][j] * 0x1p-14f);
                    int delta = int(std::fabs(scores[j] * 16384 - desktop_expected[sample][j]));
                    if (delta > max_desktop_lsb) max_desktop_lsb = delta;
                }
                if (repeat == 0 && sample == 0) {
                    warmed_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
                    warmed_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                    memory("first_inference", cycle);
                }
                assert(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) == warmed_internal);
                assert(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == warmed_psram);
                // Allow the idle task to run; excluded from process timing.
                vTaskDelay(1);
            }
        }
        memory("inferred", cycle);
        assert(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) == warmed_internal);
        assert(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == warmed_psram);
        assert(audio_classifier_process(handle, input, 6143) == AUDIO_CLASSIFIER_INVALID_ARG);
        assert(audio_classifier_get_result(handle, scores, 521, &written) == AUDIO_CLASSIFIER_INVALID_STATE);
        input[0] = std::numeric_limits<float>::infinity();
        assert(audio_classifier_process(handle, input, 6144) == AUDIO_CLASSIFIER_INVALID_ARG);
        input[0] = stage22_inputs[7 * 6144] * 0x1p-12f;
        assert(audio_classifier_process(handle, input, 6144) == AUDIO_CLASSIFIER_OK);
        assert(audio_classifier_get_result(handle, scores, 521, &written) == AUDIO_CLASSIFIER_OK);
        for (int j = 0; j < 521; ++j) assert(scores[j] == expected[7][j] * 0x1p-14f);
        audio_classifier_destroy(&handle);
        audio_classifier_destroy(&handle);
        assert(!handle);
        memory("destroyed", cycle);
        size_t internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        size_t psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        assert(internal == baseline_internal && psram == baseline_psram);
        if (cycle == 0) { stable_internal = internal; stable_psram = psram; }
        else { assert(internal == stable_internal); assert(psram == stable_psram); }
    }
    assert(heap_caps_check_integrity_all(true));
    printf("RESULT {\"reference_inferences\":120,\"cycles\":3,\"max_lsb_error\":0,\"max_desktop_lsb\":%d,\"process_total_us\":%lld}\n", max_desktop_lsb, total_us);
    printf("PASS stage22\n");
}
