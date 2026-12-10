#pragma once
// Triangulation diagonals for the Material graph's Wireframe node (docs/features/shader-graph.md
// 5.3, Hide Internal Edges): one byte per triangle, bit k set when the edge from corner k to
// corner k + 1 lies inside a polygon (Mesh::hidden_edges). The path tracer and the Filament
// viewport both read these, so the two renderers hide the same edges.
#include "solid/geometry/solid_mesh.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace vecto::solid {

// The mesh's own hidden edges when it has one byte per triangle, else derived from the
// triangles by derive_hidden_edges.
[[nodiscard]] std::vector<std::uint8_t> wire_hidden_edges(const Mesh& mesh);

// For meshes without polygon information (glTF, implicit surfaces): pairs of triangles that
// form a quad lose their diagonal. An edge is a diagonal when exactly two triangles share it
// (positions welded exactly), they face within about 25 degrees of each other, and it is the
// strictly longest edge of both, as a quad's diagonal is.
[[nodiscard]] std::vector<std::uint8_t> derive_hidden_edges(std::span<const Vec3> positions,
                                                            std::span<const Triangle> triangles);

// Extruded slabs (solid_extrude.cpp, the refined surface and the chamfered primitive) are laid
// out as `caps` front triangles, the same triangles reversed ({c, b, a}) for the back, then one
// quad per rim edge as two triangles {b, a, a'} and {b, a', b'}. Fills mesh.hidden_edges: each
// rim quad's diagonal, and cap edges shared by two coplanar cap triangles (the flat cap is one
// polygon; a bevel's rings stay visible).
void hide_slab_edges(Mesh& mesh, std::size_t caps);

}  // namespace vecto::solid
