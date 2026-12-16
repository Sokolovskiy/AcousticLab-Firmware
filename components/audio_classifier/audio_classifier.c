#include "audio_classifier.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct audio_classifier {
    audio_classifier_config_t config;
    audio_classifier_backend_t backend;
    void *context;
    bool result_valid;
    float scores[];
};

audio_classifier_status_t audio_classifier_create(
    const audio_classifier_config_t *config,
    const audio_classifier_backend_t *backend, void *argument,
    audio_classifier_t **out)
{
    if (!out || *out || !config || !backend || !backend->create ||
        !backend->process || !backend->destroy || !config->input_values ||
        !config->class_count || config->input_values > SIZE_MAX / sizeof(float) ||
        config->class_count > (SIZE_MAX - sizeof(audio_classifier_t)) / sizeof(float)) {
        return AUDIO_CLASSIFIER_INVALID_ARG;
    }
    audio_classifier_t *self = calloc(1, sizeof(*self) + config->class_count * sizeof(float));
    if (!self) {
        return AUDIO_CLASSIFIER_NO_MEM;
    }
    self->config = *config;
    self->backend = *backend;
    audio_classifier_status_t status = self->backend.create(&self->config, argument, &self->context);
    if (status != AUDIO_CLASSIFIER_OK) {
        if (self->context) {
            self->backend.destroy(self->context);
        }
        free(self);
        return status == AUDIO_CLASSIFIER_NO_MEM ? status : AUDIO_CLASSIFIER_BACKEND_ERROR;
    }
    *out = self;
    return AUDIO_CLASSIFIER_OK;
}

audio_classifier_status_t audio_classifier_process(audio_classifier_t *self,
                                                  const float *input,
                                                  size_t values)
{
    if (!self) {
        return AUDIO_CLASSIFIER_INVALID_ARG;
    }
    self->result_valid = false;
    if (!input || values != self->config.input_values) {
        return AUDIO_CLASSIFIER_INVALID_ARG;
    }
    for (size_t i = 0; i < values; ++i) {
        if (!isfinite(input[i])) {
            return AUDIO_CLASSIFIER_INVALID_ARG;
        }
    }
    for (size_t i = 0; i < self->config.class_count; ++i) {
        self->scores[i] = NAN;
    }
    size_t written = 0;
    if (self->backend.process(self->context, input, values, self->scores,
                             self->config.class_count, &written) != AUDIO_CLASSIFIER_OK ||
        written != self->config.class_count) {
        return AUDIO_CLASSIFIER_BACKEND_ERROR;
    }
    for (size_t i = 0; i < written; ++i) {
        if (!isfinite(self->scores[i])) {
            return AUDIO_CLASSIFIER_BACKEND_ERROR;
        }
    }
    self->result_valid = true;
    return AUDIO_CLASSIFIER_OK;
}

audio_classifier_status_t audio_classifier_get_result(
    const audio_classifier_t *self, float *scores, size_t capacity, size_t *written)
{
    if (written) {
        *written = 0;
    }
    if (!self || !scores || !written || capacity < self->config.class_count) {
        return AUDIO_CLASSIFIER_INVALID_ARG;
    }
    if (!self->result_valid) {
        return AUDIO_CLASSIFIER_INVALID_STATE;
    }
    memcpy(scores, self->scores, self->config.class_count * sizeof(float));
    *written = self->config.class_count;
    return AUDIO_CLASSIFIER_OK;
}

void audio_classifier_destroy(audio_classifier_t **self)
{
    if (self && *self) {
        (*self)->backend.destroy((*self)->context);
        free(*self);
        *self = NULL;
    }
}
