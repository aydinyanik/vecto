#pragma once
#include "vecto/core/particles_3d_frame.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace vecto::core {
// Triangles of one object's surface in the object's own frame. `pieces` names the separate
// surface each triangle belongs to: a point is inside the object when it is inside any piece,
// and the object is closed when every piece is a closed surface.
struct Particle3DSurfaceMesh final {
  std::vector<std::array<double, 3>> positions;
  std::vector<std::array<std::uint32_t, 3>> triangles;
  std::vector<std::uint32_t> pieces;
};

// Cells of padding between the surface's bounds and each side of its distance grid.
inline constexpr std::uint32_t kParticleSurfacePadding = 4;

// Bakes the distance grid of `mesh` (particles-3d.md 7.4) with `resolution` cells along the
// longest side of its bounds and kParticleSurfacePadding cells around them; the cells grow
// when the grid would hold more than kParticleSurfacePointLimit points. Distances are exact
// near the surface and carried outwards from there; inside a closed mesh they are negative.
// nullptr without a triangle that has an area.
[[nodiscard]] std::shared_ptr<const Particle3DSurfaceGrid> particle_3d_bake_surface_grid(const Particle3DSurfaceMesh& mesh,
    std::uint32_t resolution, std::uint64_t digest);

// The grid of `digest` (the identity of a mesh and its resolution): a retained one, or baked
// from `mesh()` and retained for later frame builds. nullptr when the mesh has no area.
[[nodiscard]] std::shared_ptr<const Particle3DSurfaceGrid> particle_3d_surface_grid(std::uint64_t digest,
    std::uint32_t resolution, const std::function<Particle3DSurfaceMesh()>& mesh);

// The grid of `digest`: a retained one, or `make()` retained for later frame builds (nullptr
// is not retained).
[[nodiscard]] std::shared_ptr<const Particle3DSurfaceGrid> particle_3d_retained_surface_grid(std::uint64_t digest,
    const std::function<std::shared_ptr<const Particle3DSurfaceGrid>()>& make);

// Whether every piece of `mesh` is a closed surface: after joining vertices at equal positions,
// each edge of a piece belongs to an even number of its triangles.
[[nodiscard]] bool particle_3d_surface_closed(const Particle3DSurfaceMesh& mesh);

// The grid's distance at `point` of the object's frame, as the simulation kernel reads it
// (avoid_surface.glsl): interpolated between the eight points around it; outside the grid,
// the distance at the nearest grid point plus the way to that point.
[[nodiscard]] float particle_3d_surface_distance(const Particle3DSurfaceGrid& grid, std::array<float, 3> point);
} // namespace vecto::core
