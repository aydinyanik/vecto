#pragma once
#include "skia_graph_side_image.hpp"
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core {
struct AffineTransform; struct EvaluatedEffect; struct Rect; enum class EvaluationQuality : std::uint8_t;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Tone / Highlight: recolors the incoming artwork under its matte and keeps its
// coverage. Drawn mattes come from the effect's world-anchored capture, Field
// mattes from the tone.matte parameter map; both are shaped (Expand, Softness)
// on a padded alpha plane. Light Direction mattes are computed per pixel.
[[nodiscard]] sk_sp<SkShader> tone_shader(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds, double scale,
    const core::AffineTransform& owner_world, const sk_sp<SkImage>& input, SceneDrawMetrics&,
    const GraphSideImage& wired_matte = {});
}
}
