#pragma once

#include "solid_mesh.hpp"
#include "vecto/core/parametric_3d.hpp"

namespace vecto::solid {
// Both Filament and the path tracer consume this adapter-neutral mesh. Every
// position is object-local, and normals are explicit, unit-length outward normals.
// `textured` false leaves out texture coordinates and their seam vertex copies, for
// readers of the welded shape (particle vertices and edges), not for rendering.
[[nodiscard]] Mesh make_parametric_mesh(const core::Parametric3DIntent&, bool textured = true);
}
