#include "audio_processing.h"

void audio_processing_reset(audio_processing_t *state)
{
    if (state) state->gain_q8 = AUDIO_GAIN_Q8;
}

bool audio_processing_process(audio_processing_t *state, const int32_t *input,
                              int32_t *output, size_t count,
                              audio_processing_stats_t *stats)
{
    if (!state || !input || !output || !stats || !count ||
        state->gain_q8 > AUDIO_GAIN_Q8) return false;
    for (size_t i = 0; i < count; ++i) {
        if (input[i] < -AUDIO_PCM_SCALE || input[i] >= AUDIO_PCM_SCALE) return false;
    }
    *stats = (audio_processing_stats_t){.gain_min_q8 = AUDIO_GAIN_Q8};
    for (size_t offset = 0; offset < count;) {
        size_t n = count - offset;
        if (n > AUDIO_LIMITER_BLOCK) n = AUDIO_LIMITER_BLOCK;
        uint32_t peak = 0;
        for (size_t j = 0; j < n; ++j) {
            int32_t x = input[offset + j];
            uint32_t magnitude = (uint32_t)(x < 0 ? -(int64_t)x : x);
            if (magnitude > peak) peak = magnitude;
        }
        uint32_t target = peak ? (uint32_t)((uint64_t)AUDIO_LIMITER_CEILING * 256 / peak) : AUDIO_GAIN_Q8;
        if (target > AUDIO_GAIN_Q8) target = AUDIO_GAIN_Q8;
        if (target < state->gain_q8) state->gain_q8 = target;
        else {
            state->gain_q8 += AUDIO_LIMITER_RELEASE_Q8;
            if (state->gain_q8 > target) state->gain_q8 = target;
        }
        if (state->gain_q8 < stats->gain_min_q8) stats->gain_min_q8 = state->gain_q8;
        if (state->gain_q8 > stats->gain_max_q8) stats->gain_max_q8 = state->gain_q8;
        stats->gain_sum_q8 += (uint64_t)state->gain_q8 * n;
        if (state->gain_q8 < AUDIO_GAIN_Q8) stats->active_samples += n;
        for (size_t j = 0; j < n; ++j) {
            int64_t product = (int64_t)input[offset + j] * state->gain_q8;
            /* C division truncates; explicitly implement floor for negatives. */
            int64_t value = product >= 0 ? product / 256 : -((-product + 255) / 256);
            if (value < -AUDIO_PCM_SCALE) { value = -AUDIO_PCM_SCALE; ++stats->clipped_samples; }
            if (value >= AUDIO_PCM_SCALE) { value = AUDIO_PCM_SCALE - 1; ++stats->clipped_samples; }
            output[offset + j] = (int32_t)value;
        }
        stats->samples += n;
        offset += n;
    }
    return true;
}
