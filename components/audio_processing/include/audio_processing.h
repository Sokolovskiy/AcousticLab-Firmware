#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Stage 9.1 parameters. All audio values are signed PCM24 in int32_t. */
#define AUDIO_PCM_SCALE 8388608
#define AUDIO_LIMITER_BLOCK 16U
#define AUDIO_GAIN_Q8 4096U
#define AUDIO_LIMITER_CEILING 1048576U
#define AUDIO_LIMITER_RELEASE_Q8 4U

typedef struct {
    uint32_t gain_q8;
} audio_processing_t;

typedef struct {
    uint64_t samples, active_samples, clipped_samples;
    uint64_t gain_sum_q8;
    uint32_t gain_min_q8, gain_max_q8;
} audio_processing_stats_t;

void audio_processing_reset(audio_processing_t *state);
/* Calls end a limiter block: use multiples of AUDIO_LIMITER_BLOCK except
 * the final call of a stream. State persists across calls; input/output may alias.
 * Invalid arguments/PCM are rejected before modifying state or output. */
bool audio_processing_process(audio_processing_t *state, const int32_t *input,
                              int32_t *output, size_t count,
                              audio_processing_stats_t *stats);
