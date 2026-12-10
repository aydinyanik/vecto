#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkShader;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer::detail {
sk_sp<SkShader> mosaic_shader(const core::EvaluatedEffect&, core::Rect bounds,
    core::Rect source_bounds, double scale, const sk_sp<SkImage>&);
}
