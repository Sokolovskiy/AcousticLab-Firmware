#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "audio_capture.h"
#include "audio_diagnostics.h"
#include "audio_frontend.h"
#include "audio_processing.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "driver/uart.h"
#include "hardware_config.h"
#include "stage17_fixture.h"

static int32_t block[ACOUSTICLAB_AUDIO_FRAMES];
static uint32_t crc(const void *p, size_t n) { return esp_rom_crc32_le(0, p, n); }
static void array(unsigned index, unsigned kind, const float *output) {
    printf("ARRAY %u %u %u\n", index, kind, AUDIO_FRONTEND_OUTPUT_VALUES * 4);
    fflush(stdout);
    ESP_ERROR_CHECK(uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(10000)));
    assert(uart_write_bytes(UART_NUM_0, output, AUDIO_FRONTEND_OUTPUT_VALUES * 4) == AUDIO_FRONTEND_OUTPUT_VALUES * 4);
    ESP_ERROR_CHECK(uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(10000)));
    printf("\n");
}
void app_main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 2048, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_set_baudrate(UART_NUM_0, 921600));
    printf("READY stage17\n");
    uint8_t command;
    while (uart_read_bytes(UART_NUM_0, &command, 1, pdMS_TO_TICKS(1000)) != 1 || command != 'T') {}
    audio_diagnostics_memory("baseline");
    for (unsigned cycle = 0; cycle < 3; ++cycle) {
        audio_frontend_t *frontend = NULL, *second = NULL;
        audio_capture_handle_t capture = NULL;
        ESP_ERROR_CHECK(audio_frontend_create(&frontend));
        assert(audio_frontend_create(&second) == ESP_ERR_INVALID_STATE && !second);
        int32_t *pcm = heap_caps_malloc(AUDIO_FRONTEND_INPUT_SAMPLES * 4, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        float *normalized = heap_caps_malloc(AUDIO_FRONTEND_INPUT_SAMPLES * 4, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        float *guard = heap_caps_malloc((AUDIO_FRONTEND_OUTPUT_VALUES + 2) * 4, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        assert(pcm && normalized && guard);
        float *output = guard + 1;
        guard[0] = guard[AUDIO_FRONTEND_OUTPUT_VALUES+1] = 123456.0f;
        ESP_ERROR_CHECK(audio_capture_init(&capture));
        assert(audio_capture_read(capture, block, 256) == ESP_ERR_INVALID_STATE);
        ESP_ERROR_CHECK(audio_capture_start(capture));
        assert(audio_capture_start(capture) == ESP_ERR_INVALID_STATE);
        assert(audio_capture_read(capture, block, 0) == ESP_ERR_INVALID_ARG);
        audio_diagnostics_memory("active");
        audio_processing_t state;
        audio_processing_reset(&state);
        for (unsigned offset = 0; offset < AUDIO_FRONTEND_INPUT_SAMPLES;) {
            unsigned n = AUDIO_FRONTEND_INPUT_SAMPLES - offset;
            if (n > ACOUSTICLAB_AUDIO_FRAMES) n = ACOUSTICLAB_AUDIO_FRAMES;
            ESP_ERROR_CHECK(audio_capture_read(capture, block, n));
            audio_processing_stats_t stats;
            assert(audio_processing_process(&state, block, pcm + offset, n, &stats));
            offset += n;
        }
        ESP_ERROR_CHECK(audio_capture_stop(capture));
        audio_capture_stats_t errors = audio_capture_stats(capture);
        assert(!errors.dma_overflows && !errors.read_errors);
        ESP_ERROR_CHECK(audio_capture_deinit(&capture));
        assert(!capture);
        ESP_ERROR_CHECK(audio_frontend_process_pcm24(frontend, pcm, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
        audio_diagnostics_memory("stopped");
        assert(audio_frontend_process_pcm24(frontend, pcm, 0, output, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
        assert(audio_frontend_process_pcm24(frontend, pcm, AUDIO_FRONTEND_INPUT_SAMPLES, output, 0) == ESP_ERR_INVALID_ARG);
        assert(audio_frontend_process_pcm24(frontend, pcm, AUDIO_FRONTEND_INPUT_SAMPLES, (float *)pcm, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
        assert(audio_frontend_process_pcm24(NULL, pcm, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
        assert(audio_frontend_process_pcm24(frontend, NULL, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
        for (unsigned i = 0; i < AUDIO_FRONTEND_INPUT_SAMPLES; ++i) {
            const int32_t boundary[] = {-8388608, 8388607, -1, 1};
            pcm[i] = boundary[i % 4];
            normalized[i] = pcm[i] * (1.0f / 8388608.0f);
        }
        ESP_ERROR_CHECK(audio_frontend_process_pcm24(frontend, pcm, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
        uint32_t boundary_crc = crc(output, AUDIO_FRONTEND_OUTPUT_VALUES * 4);
        ESP_ERROR_CHECK(audio_frontend_process_f32(frontend, normalized, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
        assert(crc(output, AUDIO_FRONTEND_OUTPUT_VALUES * 4) == boundary_crc);
        for (unsigned bad = 0; bad < 2; ++bad) {
            pcm[AUDIO_FRONTEND_INPUT_SAMPLES-1] = bad ? 8388608 : -8388609;
            assert(audio_frontend_process_pcm24(frontend, pcm, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
            assert(crc(output, AUDIO_FRONTEND_OUTPUT_VALUES * 4) == boundary_crc);
        }
        for (unsigned index = 0; index < INPUT_COUNT; ++index) {
            const int32_t *raw = pipeline_inputs + index * AUDIO_FRONTEND_INPUT_SAMPLES;
            ESP_ERROR_CHECK(audio_frontend_process_pcm24(frontend, raw, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
            if (!cycle) array(index, 0, output);
            audio_processing_reset(&state);
            for (unsigned offset = 0; offset < AUDIO_FRONTEND_INPUT_SAMPLES;) {
                unsigned n = AUDIO_FRONTEND_INPUT_SAMPLES - offset;
                if (n > ACOUSTICLAB_AUDIO_FRAMES) n = ACOUSTICLAB_AUDIO_FRAMES;
                audio_processing_stats_t stats;
                assert(audio_processing_process(&state, raw + offset, pcm + offset, n, &stats));
                offset += n;
            }
            assert(crc(pcm, AUDIO_FRONTEND_INPUT_SAMPLES * 4) == processed_crc[index]);
            size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            size_t external = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            ESP_ERROR_CHECK(audio_frontend_process_pcm24(frontend, pcm, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
            uint32_t expected = crc(output, AUDIO_FRONTEND_OUTPUT_VALUES * 4);
            for (unsigned i = 0; i < AUDIO_FRONTEND_INPUT_SAMPLES; ++i) normalized[i] = pcm[i] * (1.0f / 8388608.0f);
            ESP_ERROR_CHECK(audio_frontend_process_f32(frontend, normalized, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
            assert(crc(output, AUDIO_FRONTEND_OUTPUT_VALUES * 4) == expected);
            for (unsigned i = 0; i < AUDIO_FRONTEND_OUTPUT_VALUES; ++i) assert(isfinite(output[i]));
            assert(before == heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
            assert(external == heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            assert(guard[0] == 123456.0f && guard[AUDIO_FRONTEND_OUTPUT_VALUES+1] == 123456.0f);
            if (!cycle) array(index, 1, output);
        }
        heap_caps_free(pcm);
        heap_caps_free(normalized);
        heap_caps_free(guard);
        audio_frontend_destroy(&frontend);
        audio_frontend_destroy(&frontend);
        assert(!frontend && heap_caps_check_integrity_all(true));
        audio_diagnostics_memory("released");
    }
    printf("PASS stage17\n");
}
