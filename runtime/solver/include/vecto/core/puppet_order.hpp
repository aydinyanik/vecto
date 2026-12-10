#pragma once

// GAME-012: the draw order of a Mesh binding's artwork by depth. Vecto stacks its warped
// rasters with it (src/evaluation/raster_warp_item.cpp) and the game runtime the mesh
// attachments a Live Mesh moves (runtime/core/src/mesh_order.cpp), so both draw the same
// triangles in the same order (decision D8).

#include "vecto/core/puppet_mesh_data.hpp"

#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace vecto::core {

// A per-vertex value of `mesh` (its held depth or its order) at a rest point: interpolated
// in the triangle holding the point; off the mesh, at its nearest outline point; 0 when
// the mesh has neither.
[[nodiscard]] double puppet_value_at(const PuppetMesh& mesh, std::span<const float> values, Point rest) noexcept;

// One triangle to stack: the mean depth of its corners, the patch it belongs to and its
// index there (its place in the order it is given in).
struct PuppetStackTriangle final {
  float depth{};
  std::uint32_t patch{};
  std::uint32_t index{};
};

// The depth range of the triangles to stack, over their unrounded mean depths.
struct PuppetStackRange final {
  double low = std::numeric_limits<double>::infinity();
  double high = -std::numeric_limits<double>::infinity();
};

// The triangle with corner depths `a`, `b` and `c`; widens `range` by its mean.
[[nodiscard]] PuppetStackTriangle puppet_stack_triangle(float a, float b, float c, std::uint32_t patch,
                                                        std::uint32_t index, PuppetStackRange& range) noexcept;

// Whether the depths differ by more than 1e-6; when they do not, the order stays as given.
[[nodiscard]] bool puppet_stack_varies(const PuppetStackRange& range) noexcept;

// The fine depth layer (0 to 127) of a triangle depth within `range`.
[[nodiscard]] double puppet_stack_layer(float depth, const PuppetStackRange& range) noexcept;

// Sorts the triangles lowest depth first. With one texture by depth alone; otherwise
// (patches that sample their own textures) by layer, then patch, then depth. Triangles with
// equal keys keep the order they are given in. `scratch` takes as many triangles; nothing
// is allocated once its capacity suffices.
void puppet_stack_sort(std::span<PuppetStackTriangle> triangles, const PuppetStackRange& range, bool one_texture,
                       std::vector<PuppetStackTriangle>& scratch);

}  // namespace vecto::core
