#pragma once
#include "audio_classifier.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Trusted, complete, 16-byte-aligned ESP32-S3 .espdl in immutable Flash rodata.
 * Data must outlive the classifier; this is not a bounded/untrusted file parser.
 * One input/output, per-tensor INT8/INT16, flattened model-native layout.
 * Counts are checked against actual model tensors. No softmax is applied.
 * SRAM budget controls the ESP-DL planner, not total backend memory usage. */
typedef struct {
    const void *model_data;
    size_t model_size;
    int internal_ram_budget;
    bool copy_parameters;
} classifier_backend_espdl_config_t;

/* Pass this table and the config above to audio_classifier_create().
 * All instances must be serialized, including creation (ESP-DL registry).
 * Recoverable failures return status; upstream assertions/OOM in C++/kernels
 * cannot all be converted to status with the pinned runtime. */
const audio_classifier_backend_t *classifier_backend_espdl(void);

#ifdef __cplusplus
}
#endif
