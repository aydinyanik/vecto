#pragma once
#include "include/core/SkRefCnt.h"
#include <cstddef>
#include <optional>
#include <string_view>
class SkShader;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> effect_parameter(const core::EvaluatedEffect&, std::string_view property,
    double base, core::Rect bounds, double scale, double multiplier = 1);
// The value of a Field-driven parameter that is constant over the raster, such as an
// Index Field counting Repeat Iteration (one value per pass); nullopt when it varies.
[[nodiscard]] std::optional<double> uniform_effect_parameter(const core::EvaluatedEffect&, std::string_view property);
[[nodiscard]] sk_sp<SkShader> hsl_color_range_parameters(const core::EvaluatedEffect&, core::Rect, double scale);
[[nodiscard]] std::size_t effect_parameter_storage_bytes(const core::EvaluatedEffect&);
}
