#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer { struct SceneDrawMetrics; }
namespace vecto::renderer::detail {
// Adjust color morphology's alpha-weighted mean luminance entirely on the GPU.
[[nodiscard]] bool compensate_morphology_brightness(SkSurface& output,
    const sk_sp<SkImage>& input, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, SceneDrawMetrics& metrics);
}
