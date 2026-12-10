#pragma once
#include "include/core/SkRefCnt.h"
class SkShader;
namespace vecto::core { struct EvaluatedColorRangeParameter; struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> color_range_parameter_shader(
    const core::EvaluatedColorRangeParameter&, core::Rect bounds, double scale, double multiplier);
[[nodiscard]] sk_sp<SkShader> color_range_hsl_shader(const core::EvaluatedEffect&, core::Rect, double scale);
}
