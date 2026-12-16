#include "classifier_backend_espdl.h"
#include "dl_model_base.hpp"
#include <cmath>
#include <cstdint>
#include <limits>
#include <new>

namespace {
struct Context {
    dl::Model *model = nullptr;
    dl::TensorBase *input = nullptr;
    dl::TensorBase *output = nullptr;
};

void destroy(void *opaque)
{
    auto *ctx = static_cast<Context *>(opaque);
    if (ctx) {
        delete ctx->model;
        delete ctx;
    }
}

bool supported(dl::TensorBase *t, size_t count)
{
    if (!t || !t->get_element_ptr() || t->get_size() <= 0 ||
        static_cast<size_t>(t->get_size()) != count ||
        (t->dtype != dl::DATA_TYPE_INT8 && t->dtype != dl::DATA_TYPE_INT16) ||
        !t->exponent.is_valid() || t->exponent.is_per_channel() ||
        t->get_exponent() < -126 || t->get_exponent() > 126) {
        return false;
    }
    size_t product = 1;
    if (t->shape.empty()) return false;
    for (int dimension : t->shape) {
        if (dimension <= 0 || product > count / static_cast<size_t>(dimension)) return false;
        product *= dimension;
    }
    return product == count;
}

audio_classifier_status_t create(const audio_classifier_config_t *config,
                                 void *argument, void **opaque)
{
    if (!opaque) return AUDIO_CLASSIFIER_INVALID_ARG;
    *opaque = nullptr;
    auto *args = static_cast<const classifier_backend_espdl_config_t *>(argument);
    if (!config || !args || !args->model_data || args->model_size < 16 ||
        reinterpret_cast<uintptr_t>(args->model_data) % 16 || args->internal_ram_budget < 0) {
        return AUDIO_CLASSIFIER_INVALID_ARG;
    }
    auto *ctx = new (std::nothrow) Context;
    if (!ctx) return AUDIO_CLASSIFIER_NO_MEM;
    *opaque = ctx; // The wrapper destroys partial initialization on error.
    ctx->model = new (std::nothrow) dl::Model(
        static_cast<const char *>(args->model_data), fbs::MODEL_LOCATION_IN_FLASH_RODATA,
        args->internal_ram_budget, dl::MEMORY_MANAGER_GREEDY, nullptr, args->copy_parameters);
    if (!ctx->model) return AUDIO_CLASSIFIER_NO_MEM;
    if (!ctx->model->is_built() || ctx->model->get_inputs().size() != 1 ||
        ctx->model->get_outputs().size() != 1) return AUDIO_CLASSIFIER_BACKEND_ERROR;
    ctx->input = ctx->model->get_inputs().begin()->second;
    ctx->output = ctx->model->get_outputs().begin()->second;
    if (!supported(ctx->input, config->input_values) ||
        !supported(ctx->output, config->class_count)) return AUDIO_CLASSIFIER_BACKEND_ERROR;
    return AUDIO_CLASSIFIER_OK;
}

template<typename T> void quantize(dl::TensorBase *tensor, const float *input, size_t count)
{
    auto *data = tensor->get_element_ptr<T>();
    const double inverse_scale = std::ldexp(1.0, -tensor->get_exponent());
    for (size_t i = 0; i < count; ++i) {
        // ESP32-S3 symmetric half-up rounding; clamp before integer conversion.
        double value = std::floor(static_cast<double>(input[i]) * inverse_scale + 0.5);
        value = std::fmax(std::numeric_limits<T>::min(),
                          std::fmin(std::numeric_limits<T>::max(), value));
        data[i] = static_cast<T>(value);
    }
}

audio_classifier_status_t process(void *opaque, const float *input, size_t count,
                                  float *scores, size_t capacity, size_t *written)
{
    if (written) *written = 0;
    auto *ctx = static_cast<Context *>(opaque);
    if (!ctx || !input || !scores || !written || !ctx->model->is_built() ||
        count != static_cast<size_t>(ctx->input->get_size()) ||
        capacity < static_cast<size_t>(ctx->output->get_size())) return AUDIO_CLASSIFIER_INVALID_ARG;
    for (size_t i = 0; i < count; ++i) {
        if (!std::isfinite(input[i])) return AUDIO_CLASSIFIER_INVALID_ARG;
    }
    if (ctx->input->dtype == dl::DATA_TYPE_INT8) quantize<int8_t>(ctx->input, input, count);
    else quantize<int16_t>(ctx->input, input, count);
    ctx->model->run(dl::RUNTIME_MODE_SINGLE_CORE); // Upstream returns void.
    const float scale = std::ldexp(1.0f, ctx->output->get_exponent());
    const size_t outputs = ctx->output->get_size();
    for (size_t i = 0; i < outputs; ++i) {
        const int value = ctx->output->dtype == dl::DATA_TYPE_INT8
            ? ctx->output->get_element_ptr<int8_t>()[i] : ctx->output->get_element_ptr<int16_t>()[i];
        scores[i] = value * scale;
        if (!std::isfinite(scores[i])) return AUDIO_CLASSIFIER_BACKEND_ERROR;
    }
    *written = outputs;
    return AUDIO_CLASSIFIER_OK;
}
const audio_classifier_backend_t backend = {create, process, destroy};
} // namespace

extern "C" const audio_classifier_backend_t *classifier_backend_espdl(void)
{
    return &backend;
}
