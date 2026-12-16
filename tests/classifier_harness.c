/* Synthetic API tests; no model, audio service, FFT or hardware access. */
#include "audio_classifier.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { \
    printf("FAIL line %d: %s\n", __LINE__, #x); abort(); \
} } while (0)
#define OK AUDIO_CLASSIFIER_OK
#define ARG AUDIO_CLASSIFIER_INVALID_ARG
#define STATE AUDIO_CLASSIFIER_INVALID_STATE
#define ERROR AUDIO_CLASSIFIER_BACKEND_ERROR
#define OOM AUDIO_CLASSIFIER_NO_MEM

static size_t wrapper_live, wrapper_allocations;
static int fail_allocation;

/* Only the host classifier object is compiled with calloc/free substitutions. */
void *test_calloc(size_t count, size_t size)
{
    if (fail_allocation) {
        return NULL;
    }
    void *p = calloc(count, size);
    if (p) {
        ++wrapper_live;
        ++wrapper_allocations;
    }
    return p;
}

void test_free(void *p)
{
    if (p) {
        CHECK(wrapper_live > 0);
        --wrapper_live;
    }
    free(p);
}

typedef struct {
    int mode;
    audio_classifier_status_t create_status;
    int fail_without_context;
    size_t creates, destroys, calls, active;
} mock_t;

typedef struct {
    mock_t *control;
    audio_classifier_config_t config;
} mock_context_t;

static audio_classifier_status_t mock_create(const audio_classifier_config_t *config,
                                             void *argument, void **context)
{
    mock_t *control = argument;
    ++control->creates;
    if (control->fail_without_context) {
        return control->create_status;
    }
    mock_context_t *state = malloc(sizeof(*state));
    if (!state) {
        return OOM;
    }
    state->control = control;
    state->config = *config;
    *context = state;
    ++control->active;
    return control->create_status;
}

static audio_classifier_status_t mock_process(void *context, const float *input,
    size_t values, float *scores, size_t capacity, size_t *written)
{
    mock_context_t *state = context;
    mock_t *control = state->control;
    CHECK(values == state->config.input_values);
    CHECK(capacity == state->config.class_count);
    ++control->calls;
    for (size_t i = 0; i < capacity - (control->mode == 7 ? 1U : 0U); ++i) {
        scores[i] = input[0] + (float)i / 1024.0f;
    }
    *written = capacity;
    switch (control->mode) {
    case 1: scores[0] = -99.0f; return OOM;
    case 2: *written = capacity - 1; break;
    case 3: *written = capacity + 1; break;
    case 4: scores[capacity - 1] = NAN; break;
    case 5: scores[0] = INFINITY; break;
    case 6: scores[0] = -INFINITY; break;
    }
    return OK;
}

static void mock_destroy(void *context)
{
    mock_context_t *state = context;
    ++state->control->destroys;
    --state->control->active;
    free(state);
}

static const audio_classifier_backend_t backend = {mock_create, mock_process, mock_destroy};
static const float input[] = {0.25f, -2.0f, 3.0f, 0.0f};

static void lifecycle(size_t classes)
{
    mock_t mock = {0};
    audio_classifier_config_t config = {4, classes};
    audio_classifier_t *self = NULL;
    float result[524];
    size_t written = 99;
    CHECK(audio_classifier_create(&config, &backend, &mock, &self) == OK);
    CHECK(audio_classifier_create(&config, &backend, &mock, &self) == ARG);
    CHECK(mock.creates == 1);
    CHECK(audio_classifier_get_result(self, result, 524, &written) == STATE);
    CHECK(written == 0);
    size_t allocations = wrapper_allocations;
    for (int repeat = 0; repeat < 3; ++repeat) {
        CHECK(audio_classifier_process(self, input, 4) == OK);
        for (int read = 0; read < 2; ++read) {
            result[classes] = -123.0f;
            CHECK(audio_classifier_get_result(self, result, classes - 1, &written) == ARG);
            CHECK(written == 0);
            CHECK(audio_classifier_get_result(self, result, 524, &written) == OK);
            CHECK(written == classes);
            for (size_t i = 0; i < classes; ++i) {
                CHECK(result[i] == 0.25f + (float)i / 1024.0f);
            }
            CHECK(result[classes] == -123.0f);
        }
    }
    CHECK(wrapper_allocations == allocations);
    audio_classifier_destroy(&self);
    CHECK(!self && mock.active == 0 && mock.destroys == 1);
    audio_classifier_destroy(&self);
    CHECK(audio_classifier_process(self, input, 4) == ARG);
    CHECK(audio_classifier_get_result(self, result, 524, &written) == ARG);
}

static void invalid_create(void)
{
    mock_t mock = {0};
    audio_classifier_t *self = NULL;
    audio_classifier_config_t config = {4, 522};
    CHECK(audio_classifier_create(NULL, &backend, &mock, &self) == ARG);
    CHECK(audio_classifier_create(&config, NULL, &mock, &self) == ARG);
    CHECK(audio_classifier_create(&config, &backend, &mock, NULL) == ARG);
    audio_classifier_backend_t broken = backend;
    broken.create = NULL;
    CHECK(audio_classifier_create(&config, &broken, &mock, &self) == ARG);
    broken = backend; broken.process = NULL;
    CHECK(audio_classifier_create(&config, &broken, &mock, &self) == ARG);
    broken = backend; broken.destroy = NULL;
    CHECK(audio_classifier_create(&config, &broken, &mock, &self) == ARG);
    config.input_values = 0;
    CHECK(audio_classifier_create(&config, &backend, &mock, &self) == ARG);
    config.input_values = SIZE_MAX;
    CHECK(audio_classifier_create(&config, &backend, &mock, &self) == ARG);
    config.input_values = 4; config.class_count = 0;
    CHECK(audio_classifier_create(&config, &backend, &mock, &self) == ARG);
    config.class_count = SIZE_MAX;
    CHECK(audio_classifier_create(&config, &backend, &mock, &self) == ARG);
    CHECK(!self && mock.creates == 0);
    audio_classifier_destroy(NULL);
}

static void invalid_process_and_result(void)
{
    mock_t mock = {0};
    audio_classifier_config_t config = {4, 3};
    audio_classifier_t *self = NULL;
    float result[3] = {-7, -7, -7};
    size_t written;
    CHECK(audio_classifier_create(&config, &backend, &mock, &self) == OK);
    for (int mode = 0; mode < 7; ++mode) {
        CHECK(audio_classifier_process(self, input, 4) == OK);
        size_t calls = mock.calls;
        float invalid[4] = {0, 0, 0, 0};
        if (mode >= 4) {
            invalid[3] = mode == 4 ? NAN : mode == 5 ? INFINITY : -INFINITY;
        }
        CHECK(audio_classifier_process(self, mode == 0 ? NULL : invalid,
              mode == 1 ? 0 : mode == 2 ? 3 : mode == 3 ? 5 : 4) == ARG);
        CHECK(mock.calls == calls);
        CHECK(audio_classifier_get_result(self, result, 3, &written) == STATE);
        CHECK(written == 0 && result[0] == -7);
    }
    CHECK(audio_classifier_process(self, input, 4) == OK);
    CHECK(audio_classifier_get_result(self, NULL, 3, &written) == ARG);
    CHECK(written == 0);
    CHECK(audio_classifier_get_result(self, result, 3, NULL) == ARG);
    CHECK(audio_classifier_get_result(self, result, 0, &written) == ARG);
    CHECK(audio_classifier_get_result(self, result, 3, &written) == OK);
    audio_classifier_destroy(&self);
}

static void backend_failures(void)
{
    mock_t mock = {0};
    audio_classifier_config_t config = {4, 522};
    audio_classifier_t *self = NULL;
    for (int no_context = 0; no_context < 2; ++no_context) {
        mock.fail_without_context = no_context;
        for (int failure = 0; failure < 2; ++failure) {
            mock.create_status = failure ? OOM : ARG;
            CHECK(audio_classifier_create(&config, &backend, &mock, &self) ==
                  (failure ? OOM : ERROR));
            CHECK(!self && mock.active == 0 && wrapper_live == 0);
        }
    }
    CHECK(mock.creates == 4 && mock.destroys == 2);
    mock.create_status = OK;
    mock.fail_without_context = 0;
    CHECK(audio_classifier_create(&config, &backend, &mock, &self) == OK);
    float result[522];
    size_t written;
    for (int mode = 1; mode <= 7; ++mode) {
        mock.mode = 0;
        CHECK(audio_classifier_process(self, input, 4) == OK);
        mock.mode = mode;
        CHECK(audio_classifier_process(self, input, 4) == ERROR);
        CHECK(audio_classifier_get_result(self, result, 522, &written) == STATE);
        CHECK(written == 0);
    }
    mock.mode = 0;
    CHECK(audio_classifier_process(self, input, 4) == OK);
    CHECK(audio_classifier_get_result(self, result, 522, &written) == OK);
    audio_classifier_destroy(&self);
    CHECK(mock.active == 0 && mock.destroys == 3);
}

static void independent_handles(void)
{
    mock_t mock = {0};
    audio_classifier_config_t config = {4, 1};
    audio_classifier_backend_t copied = backend;
    audio_classifier_t *a = NULL, *b = NULL;
    CHECK(audio_classifier_create(&config, &copied, &mock, &a) == OK);
    config.class_count = 522;
    CHECK(audio_classifier_create(&config, &copied, &mock, &b) == OK);
    config.input_values = 1;
    copied.process = NULL;
    CHECK(audio_classifier_process(a, input, 4) == OK);
    CHECK(audio_classifier_process(b, input, 4) == OK);
    CHECK(audio_classifier_process(b, NULL, 0) == ARG);
    float result;
    size_t written;
    CHECK(audio_classifier_get_result(a, &result, 1, &written) == OK);
    CHECK(written == 1 && result == 0.25f);
    audio_classifier_destroy(&b);
    CHECK(mock.active == 1);
    audio_classifier_destroy(&a);
    CHECK(mock.active == 0 && mock.destroys == 2);
}

static void run_tests(void)
{
    invalid_create();
    lifecycle(1);
    lifecycle(3);
    lifecycle(522);
    invalid_process_and_result();
    backend_failures();
    independent_handles();
#ifdef CLASSIFIER_HOST_TEST
    mock_t mock = {0};
    audio_classifier_config_t config = {4, 522};
    audio_classifier_t *self = NULL;
    fail_allocation = 1;
    CHECK(audio_classifier_create(&config, &backend, &mock, &self) == OOM);
    CHECK(!self && mock.creates == 0);
    fail_allocation = 0;
    CHECK(wrapper_live == 0);
    printf("Classifier: 8 groups PASS; lifecycle 1/3/522, faults, isolation, allocation balance\n");
#else
    printf("Classifier: 7 groups PASS (no host allocation injection)\n");
#endif
}

#ifdef CLASSIFIER_HOST_TEST
int main(void) { run_tests(); return 0; }
#else
void app_main(void) { run_tests(); }
#endif
