#include "classifier_backend_espdl.h"
#include "fixture.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "dl_model_base.hpp"
#include "trace_names.h"
#include <cassert>
#include <cmath>
#include <cstdio>

extern const unsigned char stage24_model[], stage24_model_end[];
extern const int16_t stage24_inputs[];
static float input[6144];
static int16_t first[8][522];

extern "C" void app_main(void)
{
    uart_config_t uart = {};
    uart.baud_rate = 921600;
    uart.data_bits = UART_DATA_8_BITS;
    uart.parity = UART_PARITY_DISABLE;
    uart.stop_bits = UART_STOP_BITS_1;
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_0, &uart));
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 256, 0, 0, nullptr, 0));
    printf("READY stage24\n");
    uint8_t command = 0;
    while (command != 'T') uart_read_bytes(UART_NUM_0, &command, 1, portMAX_DELAY);
    classifier_backend_espdl_config_t args = {
        stage24_model, size_t(stage24_model_end-stage24_model), 128*1024, false};
    audio_classifier_config_t config = {6144, 522};
    int max_error = 0;
    unsigned mismatches = 0;
    for (int cycle = 0; cycle < 3; ++cycle) {
        audio_classifier_t *handle = nullptr;
        assert(audio_classifier_create(&config, classifier_backend_espdl(), &args, &handle) == AUDIO_CLASSIFIER_OK);
        for (int repeat = 0; repeat < 5; ++repeat) {
            for (int sample = 0; sample < 8; ++sample) {
                for (int i = 0; i < 6144; ++i) input[i] = stage24_inputs[sample*6144+i]*INPUT_SCALE;
                int64_t start = esp_timer_get_time();
                assert(audio_classifier_process(handle, input, 6144) == AUDIO_CLASSIFIER_OK);
                int64_t elapsed = esp_timer_get_time()-start;
                float scores[522];
                size_t written = 0;
                assert(audio_classifier_get_result(handle, scores, 522, &written) == AUDIO_CLASSIFIER_OK);
                assert(written == 522);
                printf("OUTPUT {\"cycle\":%d,\"repeat\":%d,\"sample\":%d,\"us\":%lld,\"scores\":[", cycle, repeat, sample, elapsed);
                for (int j = 0; j < 522; ++j) {
                    int16_t integer = int16_t(std::lround(scores[j]/OUTPUT_SCALE));
                    if (!cycle && !repeat) first[sample][j] = integer;
                    else assert(integer == first[sample][j]);
                    int delta = std::abs(int(integer)-int(expected[sample][j]));
                    if (delta) ++mismatches;
                    if (delta > max_error) max_error = delta;
                    printf("%s%d", j ? "," : "", integer);
                }
                printf("]}\n");
                assert(heap_caps_check_integrity_all(true));
                vTaskDelay(1);
            }
        }
        audio_classifier_destroy(&handle);
        assert(!handle);
        printf("CLEANUP {\"cycle\":%d,\"internal_free\":%u,\"psram_free\":%u}\n", cycle,
            unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)),
            unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)));
    }
    printf("NUMERICAL {\"max_lsb\":%d,\"mismatches\":%u}\n", max_error, mismatches);
    {
        dl::Model model(reinterpret_cast<const char *>(stage24_model),
            fbs::MODEL_LOCATION_IN_FLASH_RODATA, 128*1024, dl::MEMORY_MANAGER_GREEDY, nullptr, false);
        auto *logit = model.get_intermediate(LOGIT_NAME);
        auto *conv = model.get_intermediate(CONV_NAME);
        assert(logit && conv);
        dl::TensorBase saved_logit(logit->shape, nullptr, logit->get_exponent(), logit->dtype);
        dl::TensorBase saved_conv(conv->shape, nullptr, conv->get_exponent(), conv->dtype);
        for (int sample = 0; sample < 8; ++sample) {
            auto inputs = model.get_inputs();
            auto *in = inputs.begin()->second;
            memcpy(in->get_element_ptr(), stage24_inputs+sample*6144, 6144*sizeof(int16_t));
            model.run(inputs, dl::RUNTIME_MODE_SINGLE_CORE, {{LOGIT_NAME, &saved_logit}, {CONV_NAME, &saved_conv}});
            for (auto item : {std::make_pair("logit", &saved_logit), std::make_pair("conv", &saved_conv)}) {
                if (item.second == &saved_conv && sample != 1) continue;
                printf("TRACE {\"sample\":%d,\"name\":\"%s\",\"exponent\":%d,\"values\":[", sample, item.first, item.second->get_exponent());
                auto *data = item.second->get_element_ptr<int16_t>();
                for (int i = 0; i < item.second->get_size(); ++i) printf("%s%d", i ? "," : "", data[i]);
                printf("]}\n");
            }
            vTaskDelay(1);
        }
    }
    // Execution completion is separate from numerical parity.
    printf("PASS stage24\n");
}
