#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "audio_config.h"
#ifdef __cplusplus
extern "C" {
#endif

#define AUDIO_FRONTEND_SAMPLE_RATE_HZ ACOUSTICLAB_AUDIO_RATE_HZ
#define AUDIO_FRONTEND_WINDOW_SAMPLES 400U
#define AUDIO_FRONTEND_HOP_SAMPLES 160U
#define AUDIO_FRONTEND_FFT_SIZE 512U
#define AUDIO_FRONTEND_SPECTRUM_BINS (AUDIO_FRONTEND_FFT_SIZE / 2U + 1U)
#define AUDIO_FRONTEND_MEL_BINS 64U
#define AUDIO_FRONTEND_FRAMES 96U
#define AUDIO_FRONTEND_INPUT_SAMPLES     ((AUDIO_FRONTEND_FRAMES - 1U) * AUDIO_FRONTEND_HOP_SAMPLES + AUDIO_FRONTEND_WINDOW_SAMPLES)
#define AUDIO_FRONTEND_OUTPUT_VALUES (AUDIO_FRONTEND_FRAMES * AUDIO_FRONTEND_MEL_BINS)
#define AUDIO_FRONTEND_LOG_OFFSET 0.001f

typedef struct audio_frontend audio_frontend_t;

/* Single owner of ESP-DSP's global FFT state. *out must initially be NULL.
 * All working storage is allocated in internal SRAM here, never in process.
 * Lifecycle and processing calls must be serialized by the caller. Other
 * components must not initialize/use/deinitialize ESP-DSP FFT while owned. */
esp_err_t audio_frontend_create(audio_frontend_t **out);
/* Exact mono PCM16 patch; output is row-major [96][64] natural log-mel.
 * Capacities are element counts; output needs at least OUTPUT_VALUES.
 * Buffers must not overlap. On failure, output contents are unspecified. */
esp_err_t audio_frontend_process_pcm16(audio_frontend_t *self,
    const int16_t *pcm, size_t samples, float *output, size_t capacity);
/* Signed PCM24-in-int32, [-8388608,8388607], scaled by 1/8388608.
 * Preserves all 24 bits; uses the existing internal normalization workspace. */
esp_err_t audio_frontend_process_pcm24(audio_frontend_t *self,
    const int32_t *pcm, size_t samples, float *output, size_t capacity);
/* Normalized mono float input in [-1,1], finite only; no implicit padding.
 * PCM24 callers may explicitly scale by 1/8388608 before calling. */
esp_err_t audio_frontend_process_f32(audio_frontend_t *self,
    const float *pcm, size_t samples, float *output, size_t capacity);
/* NULL is harmless; clears *self. Caller must ensure no call is in flight. */
void audio_frontend_destroy(audio_frontend_t **self);

#ifdef __cplusplus
}
#endif
