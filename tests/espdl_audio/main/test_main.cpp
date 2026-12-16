#include "classifier_backend_espdl.h"
#include "audio_frontend.h"
extern "C" {
#include "audio_processing.h"
}
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cassert>
#include <cstdio>

extern const unsigned char stage24_model[], stage24_model_end[];
extern const int32_t stage24_wav[];
extern "C" void app_main(void)
{
    uart_config_t uart = {};
    uart.baud_rate=921600; uart.data_bits=UART_DATA_8_BITS; uart.parity=UART_PARITY_DISABLE; uart.stop_bits=UART_STOP_BITS_1;
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_0,&uart));
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0,256,0,0,nullptr,0));
    printf("READY stage24wav\n");
    uint8_t command=0;
    while(command!='T') uart_read_bytes(UART_NUM_0,&command,1,portMAX_DELAY);
    auto *pcm=static_cast<int32_t*>(heap_caps_malloc(15600*sizeof(int32_t),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    auto *features=static_cast<float*>(heap_caps_malloc(3*6144*sizeof(float),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    assert(pcm && features);
    audio_frontend_t *frontend=nullptr;
    ESP_ERROR_CHECK(audio_frontend_create(&frontend));
    for(int sample=0;sample<3;++sample) {
        audio_processing_t processing;
        audio_processing_reset(&processing);
        for(size_t offset=0;offset<15600;offset+=256) {
            size_t count=15600-offset; if(count>256) count=256;
            audio_processing_stats_t stats;
            assert(audio_processing_process(&processing,stage24_wav+sample*15600+offset,pcm+offset,count,&stats));
        }
        int64_t begin=esp_timer_get_time();
        ESP_ERROR_CHECK(audio_frontend_process_pcm24(frontend,pcm,15600,features+sample*6144,6144));
        printf("FRONTEND {\"sample\":%d,\"us\":%lld}\n",sample,esp_timer_get_time()-begin);
    }
    audio_frontend_destroy(&frontend);
    heap_caps_free(pcm);
    classifier_backend_espdl_config_t args={stage24_model,size_t(stage24_model_end-stage24_model),128*1024,false};
    audio_classifier_config_t config={6144,522};
    audio_classifier_t *classifier=nullptr;
    assert(audio_classifier_create(&config,classifier_backend_espdl(),&args,&classifier)==AUDIO_CLASSIFIER_OK);
    for(int sample=0;sample<3;++sample) {
        int64_t begin=esp_timer_get_time();
        assert(audio_classifier_process(classifier,features+sample*6144,6144)==AUDIO_CLASSIFIER_OK);
        int64_t elapsed=esp_timer_get_time()-begin;
        float scores[522]; size_t written=0;
        assert(audio_classifier_get_result(classifier,scores,522,&written)==AUDIO_CLASSIFIER_OK && written==522);
        printf("WAV {\"sample\":%d,\"inference_us\":%lld,\"scores\":[",sample,elapsed);
        for(int i=0;i<522;++i) printf("%s%.8f",i ? "," : "",scores[i]);
        printf("]}\n");
        vTaskDelay(1);
    }
    audio_classifier_destroy(&classifier);
    heap_caps_free(features);
    assert(heap_caps_check_integrity_all(true));
    printf("PASS stage24wav\n");
}
