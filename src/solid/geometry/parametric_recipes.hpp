#pragma once

#include "parametric_surface.hpp"

namespace vecto::solid::parametric {
[[nodiscard]] bool build_revolution(Builder&, const core::Parametric3DIntent&);
[[nodiscard]] bool build_curves(Builder&, const core::Parametric3DIntent&);
[[nodiscard]] Curve outline_curve(const core::Parametric3DIntent&);
[[nodiscard]] bool build_solids(Builder&, const core::Parametric3DIntent&);
void build_cluster(Builder&, const core::Parametric3DIntent&);
void rounded_box(Builder&, Vector half, double radius, unsigned edge_segments,
    core::Parametric3DEdge mode, unsigned subdivisions = 1,
    const std::function<Vector(Vector)>& deform = {},
    const std::function<Vector(Vector, Vector)>& deform_normal = {});
}
