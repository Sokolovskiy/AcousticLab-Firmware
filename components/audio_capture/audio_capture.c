#include "audio_capture.h"

#include "audio_pcm24.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "hardware_config.h"

struct audio_capture {
    i2s_chan_handle_t rx;
    bool running;
    portMUX_TYPE counter_lock;
    uint32_t overflows;
    uint32_t read_errors;
    uint32_t slots[ACOUSTICLAB_AUDIO_FRAMES * 2];
};

static bool overflow(i2s_chan_handle_t channel, i2s_event_data_t *event, void *context)
{
    (void)channel;
    (void)event;
    struct audio_capture *capture = context;
    portENTER_CRITICAL_ISR(&capture->counter_lock);
    ++capture->overflows;
    portEXIT_CRITICAL_ISR(&capture->counter_lock);
    return false;
}

esp_err_t audio_capture_init(audio_capture_handle_t *handle)
{
    if (!handle || *handle) return ESP_ERR_INVALID_ARG;
    struct audio_capture *capture = heap_caps_calloc(1, sizeof(*capture), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!capture) return ESP_ERR_NO_MEM;
    capture->counter_lock = (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.dma_desc_num = ACOUSTICLAB_AUDIO_DMA_DESCRIPTORS;
    channel.dma_frame_num = ACOUSTICLAB_AUDIO_FRAMES;
    esp_err_t err = i2s_new_channel(&channel, NULL, &capture->rx);
    if (err != ESP_OK) { heap_caps_free(capture); return err; }
    i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(ACOUSTICLAB_AUDIO_RATE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = ACOUSTICLAB_MIC_BCLK_GPIO,
                     .ws = ACOUSTICLAB_MIC_WS_GPIO, .dout = I2S_GPIO_UNUSED,
                     .din = ACOUSTICLAB_MIC_DATA_GPIO},
    };
    config.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_32BIT;
    err = i2s_channel_init_std_mode(capture->rx, &config);
    if (err == ESP_OK) {
        i2s_event_callbacks_t callbacks = {.on_recv_q_ovf = overflow};
        err = i2s_channel_register_event_callback(capture->rx, &callbacks, capture);
    }
    if (err != ESP_OK) { i2s_del_channel(capture->rx); heap_caps_free(capture); return err; }
    *handle = capture;
    return ESP_OK;
}

esp_err_t audio_capture_read(audio_capture_handle_t capture, int32_t *pcm24, size_t count)
{
    if (!capture || !capture->running) return ESP_ERR_INVALID_STATE;
    if (!pcm24 || !count || count > ACOUSTICLAB_AUDIO_FRAMES) return ESP_ERR_INVALID_ARG;
    size_t bytes = 0;
    esp_err_t err = i2s_channel_read(capture->rx, capture->slots, count * 8, &bytes, ACOUSTICLAB_AUDIO_TIMEOUT_MS);
    if (err != ESP_OK || bytes != count * 8) {
        ++capture->read_errors;
        return err == ESP_OK ? ESP_ERR_INVALID_SIZE : err;
    }
    for (size_t i = 0; i < count; ++i) pcm24[i] = audio_pcm24_decode(capture->slots[2 * i]);
    return ESP_OK;
}

esp_err_t audio_capture_start(audio_capture_handle_t capture)
{
    if (!capture || capture->running) return ESP_ERR_INVALID_STATE;
    portENTER_CRITICAL(&capture->counter_lock);
    capture->overflows = 0;
    portEXIT_CRITICAL(&capture->counter_lock);
    capture->read_errors = 0;
    esp_err_t err = i2s_channel_enable(capture->rx);
    if (err != ESP_OK) return err;
    capture->running = true;
    /* Stage 9 startup settling: discard 4096 frames, outside the recording. */
    for (unsigned i = 0; i < ACOUSTICLAB_AUDIO_SETTLE_BLOCKS; ++i) {
        size_t bytes = 0;
        err = i2s_channel_read(capture->rx, capture->slots, sizeof(capture->slots), &bytes, ACOUSTICLAB_AUDIO_TIMEOUT_MS);
        if (err != ESP_OK || bytes != sizeof(capture->slots)) {
            ++capture->read_errors;
            esp_err_t stop_err = audio_capture_stop(capture);
            if (stop_err != ESP_OK) return stop_err;
            return err == ESP_OK ? ESP_ERR_INVALID_SIZE : err;
        }
    }
    return ESP_OK;
}

esp_err_t audio_capture_stop(audio_capture_handle_t capture)
{
    if (!capture || !capture->running) return ESP_ERR_INVALID_STATE;
    esp_err_t err = i2s_channel_disable(capture->rx);
    if (err == ESP_OK) capture->running = false;
    return err;
}

audio_capture_stats_t audio_capture_stats(audio_capture_handle_t capture)
{
    if (!capture) return (audio_capture_stats_t){0};
    portENTER_CRITICAL(&capture->counter_lock);
    uint32_t overflows = capture->overflows;
    portEXIT_CRITICAL(&capture->counter_lock);
    return (audio_capture_stats_t){overflows, capture->read_errors};
}

esp_err_t audio_capture_deinit(audio_capture_handle_t *handle)
{
    if (!handle || !*handle) return ESP_ERR_INVALID_ARG;
    if ((*handle)->running) {
        esp_err_t err = audio_capture_stop(*handle);
        if (err != ESP_OK) return err;
    }
    esp_err_t err = i2s_del_channel((*handle)->rx);
    if (err == ESP_OK) { heap_caps_free(*handle); *handle = NULL; }
    return err;
}
