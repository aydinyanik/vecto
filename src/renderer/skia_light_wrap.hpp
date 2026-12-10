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
// Light Wrap's light layer: light gathered just outside the incoming artwork's
// edge (or under it with Full Backdrop), carried inward by the edge distance
// field and clipped to the input coverage. `backdrop` is the captured artwork
// behind in stage raster coordinates; an object source is rendered here from
// the effect's world-anchored capture. The FX blend mode composites the result.
[[nodiscard]] sk_sp<SkShader> light_wrap_shader(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds,
    double scale, core::EvaluationQuality, const core::AffineTransform& owner_world,
    const sk_sp<SkImage>& input, const sk_sp<SkShader>& backdrop, SceneDrawMetrics&,
    const GraphSideImage& wired_light = {});
}
}
