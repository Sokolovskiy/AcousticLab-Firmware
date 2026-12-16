#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "audio_frontend.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "stage16_fixture.h"

static size_t internal_free(void) { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
static size_t psram_free(void) { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM); }
static void memory(const char *tag) {
    printf("MEM %s %u %u %u %u %u\n", tag, (unsigned)internal_free(),
        (unsigned)psram_free(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        (unsigned)uxTaskGetStackHighWaterMark(NULL));
}
void app_main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 2048, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_set_baudrate(UART_NUM_0, 921600));
    printf("READY stage16\n");
    uint8_t command;
    while (uart_read_bytes(UART_NUM_0, &command, 1, pdMS_TO_TICKS(1000)) != 1 || command != 'T') {}
    memory("baseline");
    for (int cycle = 0; cycle < 3; ++cycle) {
        audio_frontend_t *frontend = NULL, *second = NULL;
        assert(audio_frontend_create(NULL) == ESP_ERR_INVALID_ARG);
        int64_t start = esp_timer_get_time();
        ESP_ERROR_CHECK(audio_frontend_create(&frontend));
        printf("INIT %lld\n", (long long)(esp_timer_get_time() - start));
        assert(audio_frontend_create(&second) == ESP_ERR_INVALID_STATE && !second);
        assert(audio_frontend_create(&frontend) == ESP_ERR_INVALID_ARG);
        memory("frontend");
        float *allocation = heap_caps_malloc((AUDIO_FRONTEND_OUTPUT_VALUES + 2) * sizeof(float), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        float *input = heap_caps_malloc(AUDIO_FRONTEND_INPUT_SAMPLES * sizeof(float), MALLOC_CAP_SPIRAM);
        assert(allocation && input);
        float *output = allocation + 1;
        allocation[0] = allocation[AUDIO_FRONTEND_OUTPUT_VALUES + 1] = 123456.0f;
        memset(input, 0, AUDIO_FRONTEND_INPUT_SAMPLES * sizeof(float));
        assert(audio_frontend_process_f32(NULL, input, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
        assert(audio_frontend_process_f32(frontend, input, 0, output, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
        assert(audio_frontend_process_f32(frontend, input, AUDIO_FRONTEND_INPUT_SAMPLES, output, 0) == ESP_ERR_INVALID_ARG);
        assert(audio_frontend_process_f32(frontend, input, AUDIO_FRONTEND_INPUT_SAMPLES, input, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
        const float invalid[] = {NAN, INFINITY, -INFINITY, 1.001f, -1.001f};
        for (unsigned i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i) {
            input[AUDIO_FRONTEND_INPUT_SAMPLES-1] = invalid[i];
            assert(audio_frontend_process_f32(frontend, input, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
        }
        assert(audio_frontend_process_pcm16(frontend, NULL, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
        assert(audio_frontend_process_pcm16(frontend, pcm_inputs, AUDIO_FRONTEND_INPUT_SAMPLES-1, output, AUDIO_FRONTEND_OUTPUT_VALUES) == ESP_ERR_INVALID_ARG);
        assert(audio_frontend_process_pcm16(frontend, pcm_inputs, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES-1) == ESP_ERR_INVALID_ARG);
        for (unsigned j = 0; j < AUDIO_FRONTEND_INPUT_SAMPLES; ++j) input[j] = 1.0f;
        ESP_ERROR_CHECK(audio_frontend_process_f32(frontend, input, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
        for (unsigned j = 0; j < AUDIO_FRONTEND_OUTPUT_VALUES; ++j) assert(isfinite(output[j]));
        memory("allocated");
        for (unsigned index = 0; index < INPUT_COUNT; ++index) {
            const int16_t *pcm = pcm_inputs + index * AUDIO_FRONTEND_INPUT_SAMPLES;
            ESP_ERROR_CHECK(audio_frontend_process_pcm16(frontend, pcm, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
            uint32_t expected_crc = esp_rom_crc32_le(0, (uint8_t *)output, AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float));
            size_t before = internal_free(), external_before = psram_free();
            for (int run = 0; run < 10; ++run) {
                start = esp_timer_get_time();
                ESP_ERROR_CHECK(audio_frontend_process_pcm16(frontend, pcm, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
                int64_t elapsed = esp_timer_get_time() - start;
                for (unsigned j = 0; j < AUDIO_FRONTEND_OUTPUT_VALUES; ++j) assert(isfinite(output[j]));
                assert(esp_rom_crc32_le(0, (uint8_t *)output, AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float)) == expected_crc);
                printf("TIME %d %u %d %lld\n", cycle, index, run, (long long)elapsed);
                vTaskDelay(1);
            }
            assert(before == internal_free() && external_before == psram_free());
            if (cycle == 0) {
                printf("ARRAY %u %u\n", index, (unsigned)(AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float)));
                fflush(stdout);
                ESP_ERROR_CHECK(uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(10000)));
                assert(uart_write_bytes(UART_NUM_0, output, AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float)) == AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float));
                ESP_ERROR_CHECK(uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(10000)));
                printf("\n");
            }
            for (unsigned j = 0; j < AUDIO_FRONTEND_INPUT_SAMPLES; ++j) input[j] = pcm[j] * (1.0f/32768.0f);
            ESP_ERROR_CHECK(audio_frontend_process_f32(frontend, input, AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
            assert(esp_rom_crc32_le(0, (uint8_t *)output, AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float)) == expected_crc);
            assert(allocation[0] == 123456.0f && allocation[AUDIO_FRONTEND_OUTPUT_VALUES+1] == 123456.0f);
        }
        heap_caps_free(input);
        heap_caps_free(allocation);
        audio_frontend_destroy(&frontend);
        assert(!frontend);
        audio_frontend_destroy(&frontend);
        audio_frontend_destroy(NULL);
        assert(heap_caps_check_integrity_all(true));
        memory("released");
    }
    printf("PASS stage16\n");
}
