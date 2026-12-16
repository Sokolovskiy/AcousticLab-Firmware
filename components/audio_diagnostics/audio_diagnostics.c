#include "audio_diagnostics.h"

#include <inttypes.h>
#include <math.h>
#include "esp_heap_caps.h"
#include "esp_log.h"

void audio_diagnostics_reset(audio_diagnostics_t *d)
{
    *d = (audio_diagnostics_t){.processing.gain_min_q8 = AUDIO_GAIN_Q8};
}

void audio_diagnostics_add(audio_diagnostics_t *d, const int32_t *raw,
                           const int32_t *processed, size_t count,
                           const audio_processing_stats_t *p)
{
    for (size_t i = 0; i < count; ++i) {
        uint32_t a = (uint32_t)(raw[i] < 0 ? -(int64_t)raw[i] : raw[i]);
        uint32_t b = (uint32_t)(processed[i] < 0 ? -(int64_t)processed[i] : processed[i]);
        if (a > d->raw_peak) d->raw_peak = a;
        if (b > d->processed_peak) d->processed_peak = b;
        double x = (double)raw[i] / AUDIO_PCM_SCALE, y = (double)processed[i] / AUDIO_PCM_SCALE;
        d->raw_energy += x * x;
        d->processed_energy += y * y;
        d->raw_rails += raw[i] == -AUDIO_PCM_SCALE || raw[i] == AUDIO_PCM_SCALE - 1;
        d->processed_rails += processed[i] == -AUDIO_PCM_SCALE || processed[i] == AUDIO_PCM_SCALE - 1;
    }
    d->samples += count;
    d->processing.samples += p->samples;
    d->processing.active_samples += p->active_samples;
    d->processing.clipped_samples += p->clipped_samples;
    d->processing.gain_sum_q8 += p->gain_sum_q8;
    if (p->gain_min_q8 < d->processing.gain_min_q8) d->processing.gain_min_q8 = p->gain_min_q8;
    if (p->gain_max_q8 > d->processing.gain_max_q8) d->processing.gain_max_q8 = p->gain_max_q8;
}

void audio_diagnostics_log(const audio_diagnostics_t *d, audio_capture_stats_t capture)
{
    double n = d->samples ? (double)d->samples : 1;
    ESP_LOGI("audio_diag", "samples=%" PRIu64 " raw_peak=%.9f raw_rms=%.9f processed_peak=%.9f processed_rms=%.9f",
             d->samples, (double)d->raw_peak / AUDIO_PCM_SCALE, sqrt(d->raw_energy / n),
             (double)d->processed_peak / AUDIO_PCM_SCALE, sqrt(d->processed_energy / n));
    ESP_LOGI("audio_diag", "rms_gain=%.6f gain_defined=%u gain_min=%.6f gain_mean=%.6f gain_max=%.6f active=%" PRIu64 " clipped=%" PRIu64 " raw_rails=%" PRIu64 " processed_rails=%" PRIu64 " dma_overflows=%" PRIu32 " read_errors=%" PRIu32,
             d->raw_energy ? sqrt(d->processed_energy / d->raw_energy) : 0, d->raw_energy > 0,
             d->processing.gain_min_q8 / 256.0, d->processing.gain_sum_q8 / (256.0 * n),
             d->processing.gain_max_q8 / 256.0, d->processing.active_samples,
             d->processing.clipped_samples, d->raw_rails, d->processed_rails,
             capture.dma_overflows, capture.read_errors);
}

void audio_diagnostics_memory(const char *phase)
{
    ESP_LOGI("audio_memory", "%s internal=%zu psram=%zu largest_internal=%zu largest_psram=%zu min_internal=%zu min_psram=%zu",
             phase, heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT),
             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT),
             heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}
