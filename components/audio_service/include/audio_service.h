#pragma once
#include <stdbool.h>
#include "esp_err.h"

/* One caller owns all calls, including logging. No background task. The service
 * owns the sole frontend/FFT instance while active. step consumes one DMA block.
 * A failed step must be followed by stop; failed cleanup blocks the next start
 * until stop succeeds. stop is idempotent and retains final session diagnostics.
 * Static singleton: recording mode must only run when is_idle is true. */
esp_err_t audio_service_start(void);
esp_err_t audio_service_step(void);
esp_err_t audio_service_stop(void);
bool audio_service_is_idle(void);
void audio_service_log(void);
