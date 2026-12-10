#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer::detail {
void apply_effect_opacity(SkSurface&, const sk_sp<SkImage>& input,
    const core::EvaluatedEffect&, core::Rect bounds, double raster_scale);
}
