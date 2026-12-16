#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

/* One caller owns all calls, including logging. Ownership may transfer only
 * when no call is in flight. The service creates no background task. It
 * owns the sole frontend/FFT instance while active. step consumes one DMA block.
 * A failed step must be followed by stop; failed cleanup blocks the next start
 * until stop succeeds. stop is idempotent and retains final session diagnostics.
 * Static singleton: recording mode must only run when is_idle is true. */
esp_err_t audio_service_start(void);
esp_err_t audio_service_step(void);
esp_err_t audio_service_stop(void);
bool audio_service_is_idle(void);
void audio_service_log(void);
/* Same single owner as step. Exchanges the newest completed patch with a
 * disjoint caller-owned OUTPUT_VALUES float buffer; no copy/allocation. On success the
 * service owns the supplied buffer and caller owns the returned patch. The
 * timestamp is frontend start time (latest complete PCM window), in boot us.
 * Callers must return/free their buffers only after inference has finished. */
esp_err_t audio_service_exchange_patch(float **buffer, size_t capacity,
                                     uint64_t *sequence, int64_t *timestamp_us);
