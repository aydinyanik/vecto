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
// Ambient Occlusion FX (texture-maps.md section 4): horizon-based occlusion of the
// Source Channel height, keeping the input's alpha. One height pass, the shared blur
// pyramid of that height (one level per octave of the largest reach) and one shading
// pass whose samples step outward geometrically and read the level matching their
// spacing, so the work per pixel grows with log2 of Distance; no readbacks.
[[nodiscard]] sk_sp<SkShader> ambient_occlusion_fx_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, core::EvaluationQuality, const sk_sp<SkImage>& input, SceneDrawMetrics&);
// Samples along each direction for a reach of `reach_pixels` stage pixels: two per
// octave, anchored at the reach, the innermost about one pixel out.
[[nodiscard]] int ambient_occlusion_steps(double reach_pixels) noexcept;
}
}
