#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct audio_capture *audio_capture_handle_t;
typedef struct {
    uint32_t dma_overflows, read_errors;
} audio_capture_stats_t;

/* Single caller/task owns the handle and its lifecycle. Allocations only at init.
 * Failed reads return no usable samples. Stop precedes stats/reset/deinit. */
esp_err_t audio_capture_init(audio_capture_handle_t *handle);
esp_err_t audio_capture_start(audio_capture_handle_t handle);
esp_err_t audio_capture_read(audio_capture_handle_t handle, int32_t *pcm24, size_t count);
esp_err_t audio_capture_stop(audio_capture_handle_t handle);
audio_capture_stats_t audio_capture_stats(audio_capture_handle_t handle);
esp_err_t audio_capture_deinit(audio_capture_handle_t *handle);
