#pragma once

#include "include/core/SkRefCnt.h"

class SkImage;
class SkShader;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }

namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> invert_colors_shader(const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, const sk_sp<SkImage>& input);
} // namespace vecto::renderer::detail
