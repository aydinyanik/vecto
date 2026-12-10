#pragma once
#include "include/core/SkRefCnt.h"
#include "include/core/SkShader.h"
#include "vecto/core/document_primitives.hpp"
namespace vecto::core { struct EvaluatedNoiseFieldParameter; }
namespace vecto::renderer::detail {
// An FX parameter driven per pixel by a Noise Field, in the FX raster's pixel space like
// effect_parameter.
[[nodiscard]] sk_sp<SkShader> noise_field_parameter_shader(const core::EvaluatedNoiseFieldParameter& parameter,
    core::Rect bounds, double scale, double multiplier);
}
