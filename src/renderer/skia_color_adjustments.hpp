#pragma once
#include "include/core/SkRefCnt.h"
class SkShader;
class SkImage;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> color_adjustment_shader(const core::EvaluatedEffect&,
    core::Rect bounds,double raster_scale,const sk_sp<SkImage>& input);
}
