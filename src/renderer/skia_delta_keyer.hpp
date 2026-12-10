#pragma once
#include "skia_graph_side_image.hpp"
#include "skia_keying.hpp"
namespace vecto::renderer::detail {
// `graph_sides` holds the images an FX Graph wires into Clean Plate, Solid and Garbage
// (Analysis is resolved by the caller into `analysis`).
sk_sp<SkShader> delta_keyer_shader(SkSurface&,const core::EvaluatedEffect&,core::Rect,
    double scale,core::AffineTransform owner_world,const sk_sp<SkImage>&,SceneDrawMetrics&,const sk_sp<SkImage>& analysis = {},
    GraphSideImages graph_sides = {});
} // namespace vecto::renderer::detail
