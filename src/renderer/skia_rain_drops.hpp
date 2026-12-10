#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core {
struct EvaluatedEffect; struct Rect;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Rain Drops: writes the evaluated water as greyscale height into the stage
// (pixels of `bounds` at `scale`), clipped to the input's coverage. Drops and
// trails are one signed distance field on the GPU, joined by a smooth union.
// Fog Blur, the Rain Drops output that is not in the image: the artwork behind, blurred
// where the glass is fogged and sharp on wiped tracks, for a Surface Map after the FX.
// Returns `backdrop` unchanged when Fog Blur is off.
[[nodiscard]] sk_sp<SkShader> rain_drops_frosted_backdrop(SkSurface&, const sk_sp<SkShader>& backdrop,
    const core::EvaluatedEffect& rain, core::Rect bounds, double scale, SceneDrawMetrics&);
[[nodiscard]] bool draw_rain_drops_stage(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds, double scale,
    const sk_sp<SkImage>& input, SceneDrawMetrics&);
} // namespace detail
} // namespace vecto::renderer
