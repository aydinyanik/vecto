#pragma once

#include "skia_light_spread.hpp"

#include "include/core/SkRefCnt.h"

class SkImage;
class SkShader;
class SkSurface;

namespace vecto::core {
struct EvaluatedEffect;
struct Rect;
}

namespace vecto::renderer {
struct SceneDrawMetrics;

namespace detail {
// Whether any Erode / Dilate light control (Highlights, Falloff, Fringe)
// changes the result, as a constant or through a spatial Field.
[[nodiscard]] bool morphology_light_active(const core::EvaluatedEffect& effect);

// Erode / Dilate with the light controls. Erosion is unchanged. Dilation spreads a
// highlight copy of the input (Threshold/Knee) in one banded traversal that
// weights each footprint sample by its Falloff ring band and resolves per-channel
// Fringe radii; band terraces are smoothed by a small blur, and the light then
// combines with the input like the plain dilation (per-channel maximum, or the
// higher-coverage sample with Alpha Only).
// kernel carries the footprint shape, Smooth, Angle and Aspect; erode is ignored.
[[nodiscard]] bool draw_morphology_light(SkSurface& output, const sk_sp<SkImage>& input,
    const core::EvaluatedEffect& effect, core::Rect bounds, double scale, const sk_sp<SkShader>& distance,
    const NeighborhoodKernel& kernel, double minimum, double maximum, SceneDrawMetrics& metrics);
}  // namespace detail
}  // namespace vecto::renderer
