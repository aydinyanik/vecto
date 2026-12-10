#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkShader;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> threshold_shader(const core::EvaluatedEffect&, core::Rect bounds,
    double raster_scale, const sk_sp<SkImage>& input);
}
