#include "audio_frontend.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include "esp_dsp.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "coefficients.h"

struct audio_frontend {
    float fft[2 * AUDIO_FRONTEND_FFT_SIZE] __attribute__((aligned(16)));
    float magnitude[AUDIO_FRONTEND_SPECTRUM_BINS];
    float normalized[AUDIO_FRONTEND_INPUT_SAMPLES];
};

static portMUX_TYPE ownership_lock = portMUX_INITIALIZER_UNLOCKED;
static bool owned;

_Static_assert(AUDIO_FRONTEND_SAMPLE_RATE_HZ == 16000U, "Stage 8 coefficients require 16 kHz");
_Static_assert(sizeof(hann) / sizeof(hann[0]) == AUDIO_FRONTEND_WINDOW_SAMPLES, "Hann size");
_Static_assert(sizeof(mel_offsets) / sizeof(mel_offsets[0]) == AUDIO_FRONTEND_MEL_BINS + 1, "Mel size");
_Static_assert(sizeof(mel_bins) / sizeof(mel_bins[0]) == sizeof(mel_values) / sizeof(mel_values[0]), "Sparse weights");

static void release_owner(void)
{
    portENTER_CRITICAL(&ownership_lock);
    owned = false;
    portEXIT_CRITICAL(&ownership_lock);
}

esp_err_t audio_frontend_create(audio_frontend_t **out)
{
    if (!out || *out) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&ownership_lock);
    bool unavailable = owned || dsps_fft2r_initialized;
    if (!unavailable) owned = true;
    portEXIT_CRITICAL(&ownership_lock);
    if (unavailable) return ESP_ERR_INVALID_STATE;
    audio_frontend_t *self = heap_caps_aligned_alloc(16, sizeof(*self),
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!self) {
        release_owner();
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = dsps_fft2r_init_fc32(NULL, AUDIO_FRONTEND_FFT_SIZE);
    if (err != ESP_OK) {
        /* ESP-DSP may have allocated a partial table before reporting failure. */
        dsps_fft2r_deinit_fc32();
        heap_caps_free(self);
        release_owner();
        return err;
    }
    *out = self;
    return ESP_OK;
}

void audio_frontend_destroy(audio_frontend_t **self)
{
    if (!self || !*self) return;
    dsps_fft2r_deinit_fc32();
    heap_caps_free(*self);
    *self = NULL;
    release_owner();
}

static bool overlaps(const void *a, size_t an, const void *b, size_t bn)
{
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    return x <= y ? y - x < an : x - y < bn;
}

static esp_err_t validate(audio_frontend_t *self, const void *pcm,
    size_t samples, size_t width, float *output, size_t capacity)
{
    if (!self || !pcm || !output || samples != AUDIO_FRONTEND_INPUT_SAMPLES ||
        capacity < AUDIO_FRONTEND_OUTPUT_VALUES ||
        overlaps(pcm, samples * width, output, AUDIO_FRONTEND_OUTPUT_VALUES * sizeof(float)))
        return ESP_ERR_INVALID_ARG;
    return ESP_OK;
}

static esp_err_t compute(audio_frontend_t *self, const float *pcm, float *output)
{
    for (unsigned frame = 0; frame < AUDIO_FRONTEND_FRAMES; ++frame) {
        for (unsigned i = 0; i < AUDIO_FRONTEND_FFT_SIZE; ++i) {
            self->fft[2*i] = i < AUDIO_FRONTEND_WINDOW_SAMPLES ?
                pcm[frame * AUDIO_FRONTEND_HOP_SAMPLES + i] * hann[i] : 0;
            self->fft[2*i+1] = 0;
        }
        esp_err_t err = dsps_fft2r_fc32(self->fft, AUDIO_FRONTEND_FFT_SIZE);
        if (err != ESP_OK) return err;
        err = dsps_bit_rev_fc32(self->fft, AUDIO_FRONTEND_FFT_SIZE);
        if (err != ESP_OK) return err;
        for (unsigned k = 0; k < AUDIO_FRONTEND_SPECTRUM_BINS; ++k) {
            float re = self->fft[2*k], im = self->fft[2*k+1];
            self->magnitude[k] = sqrtf(re*re + im*im);
            if (!isfinite(self->magnitude[k])) return ESP_FAIL;
        }
        for (unsigned m = 0; m < AUDIO_FRONTEND_MEL_BINS; ++m) {
            float sum = 0;
            for (unsigned j = mel_offsets[m]; j < mel_offsets[m+1]; ++j)
                sum += self->magnitude[mel_bins[j]] * mel_values[j];
            float value = logf(sum + AUDIO_FRONTEND_LOG_OFFSET);
            if (!isfinite(value)) return ESP_FAIL;
            output[frame * AUDIO_FRONTEND_MEL_BINS + m] = value;
        }
    }
    return ESP_OK;
}

esp_err_t audio_frontend_process_f32(audio_frontend_t *self,
    const float *pcm, size_t samples, float *output, size_t capacity)
{
    esp_err_t err = validate(self, pcm, samples, sizeof(*pcm), output, capacity);
    if (err != ESP_OK) return err;
    for (unsigned i = 0; i < samples; ++i)
        if (!isfinite(pcm[i]) || pcm[i] < -1.0f || pcm[i] > 1.0f)
            return ESP_ERR_INVALID_ARG;
    return compute(self, pcm, output);
}

esp_err_t audio_frontend_process_pcm16(audio_frontend_t *self,
    const int16_t *pcm, size_t samples, float *output, size_t capacity)
{
    esp_err_t err = validate(self, pcm, samples, sizeof(*pcm), output, capacity);
    if (err != ESP_OK) return err;
    for (unsigned i = 0; i < samples; ++i)
        self->normalized[i] = pcm[i] * (1.0f / 32768.0f);
    return compute(self, self->normalized, output);
}

esp_err_t audio_frontend_process_pcm24(audio_frontend_t *self,
    const int32_t *pcm, size_t samples, float *output, size_t capacity)
{
    esp_err_t err = validate(self, pcm, samples, sizeof(*pcm), output, capacity);
    if (err != ESP_OK) return err;
    for (unsigned i = 0; i < samples; ++i)
        if (pcm[i] < -8388608 || pcm[i] > 8388607) return ESP_ERR_INVALID_ARG;
    for (unsigned i = 0; i < samples; ++i)
        self->normalized[i] = pcm[i] * (1.0f / 8388608.0f);
    return compute(self, self->normalized, output);
}
