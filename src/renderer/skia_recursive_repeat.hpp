#pragma once
#include "include/core/SkRefCnt.h"
#include "vecto/core/geometry_evaluation_context.hpp"
class SkImage;
class SkShader;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> recursive_repeat_shader(const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input);
}
