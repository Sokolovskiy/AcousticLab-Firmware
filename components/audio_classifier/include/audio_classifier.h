#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AUDIO_CLASSIFIER_OK = 0,
    AUDIO_CLASSIFIER_INVALID_ARG,
    AUDIO_CLASSIFIER_INVALID_STATE,
    AUDIO_CLASSIFIER_NO_MEM,
    AUDIO_CLASSIFIER_BACKEND_ERROR
} audio_classifier_status_t;

typedef struct audio_classifier audio_classifier_t;
typedef struct {
    size_t input_values;
    size_t class_count;
} audio_classifier_config_t;

/* Serialized, synchronous backend calls. The table is copied by create.
 * create must set *context to NULL or an owned, destroyable context even on
 * failure. destroy cannot fail and must release all backend resources.
 * process must write every score on success, set *written to the actual count,
 * respect capacity and retain no input/output pointers. Scores must be finite;
 * their meaning, class order and input layout belong to the backend contract.
 * No inference backend or trained model is supplied by this component. */
typedef struct {
    audio_classifier_status_t (*create)(const audio_classifier_config_t *config,
                                       void *argument, void **context);
    audio_classifier_status_t (*process)(void *context, const float *input,
                                        size_t values, float *scores,
                                        size_t capacity, size_t *written);
    void (*destroy)(void *context);
} audio_classifier_backend_t;

/* Counts are float elements, not bytes. Nonzero dimensions are required.
 * *out must be NULL; on failure it remains NULL. argument is borrowed for the
 * backend create call only. Backend failures are mapped to BACKEND_ERROR,
 * except create NO_MEM. All calls on a handle must be serialized by its owner. */
audio_classifier_status_t audio_classifier_create(
    const audio_classifier_config_t *config,
    const audio_classifier_backend_t *backend, void *argument,
    audio_classifier_t **out);

/* Exact configured input count, finite values only. Every attempt on a valid
 * handle invalidates the previous result, including invalid input or failure.
 * No wrapper allocation here. The input is borrowed until this call returns. */
audio_classifier_status_t audio_classifier_process(audio_classifier_t *self,
                                                  const float *input,
                                                  size_t values);

/* Copies the latest successful scores. capacity >= class_count; *written is
 * required and reset to zero on failure. Extra capacity is untouched. Before
 * process or after a failed attempt returns INVALID_STATE. Nonoverlapping
 * output/written buffers are required. Reading does not consume the result. */
audio_classifier_status_t audio_classifier_get_result(
    const audio_classifier_t *self, float *scores, size_t capacity,
    size_t *written);

/* NULL is harmless; clears *self. No calls may be in flight. */
void audio_classifier_destroy(audio_classifier_t **self);

#ifdef __cplusplus
}
#endif
