#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkSurface;
namespace vecto::core {
struct EvaluatedEffect; struct Rect;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Speed Lines: draws the evaluated owner-local layout into the stage surface
// (pixels of `bounds` at `scale`): Beta Flash fill, Paper fill, then every
// tapered line as one analytically antialiased mesh. Placement composites the
// input over or under the lines; a non-Normal FX Blend draws the lines alone
// so the shared blend stage mixes them with the input.
[[nodiscard]] bool draw_speed_lines_stage(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds, double scale,
    const sk_sp<SkImage>& input, SceneDrawMetrics&);
}
}
