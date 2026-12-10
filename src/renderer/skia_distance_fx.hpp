#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkShader;
class SkImage;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Distance FX (texture-maps.md section 5): the opaque grayscale ramp of the distance
// from the edge where the Source Channel crosses Threshold, through Falloff and Bands.
// One bounded GPU jump flood (the shared Bevel seeds) and one shading pass; no readbacks.
[[nodiscard]] sk_sp<SkShader> distance_fx_shader(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds,
    double scale, core::EvaluationQuality, const sk_sp<SkImage>& input, SceneDrawMetrics&);
}
}
