#pragma once

#include "audio_processing.h"
#include "audio_capture.h"

typedef struct {
    uint64_t samples, raw_rails, processed_rails;
    double raw_energy, processed_energy;
    uint32_t raw_peak, processed_peak;
    audio_processing_stats_t processing;
} audio_diagnostics_t;

void audio_diagnostics_reset(audio_diagnostics_t *diagnostics);
void audio_diagnostics_add(audio_diagnostics_t *diagnostics, const int32_t *raw,
                           const int32_t *processed, size_t count,
                           const audio_processing_stats_t *processing);
void audio_diagnostics_log(const audio_diagnostics_t *diagnostics, audio_capture_stats_t capture);
void audio_diagnostics_memory(const char *phase);
