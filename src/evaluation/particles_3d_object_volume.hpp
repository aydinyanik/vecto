#pragma once
#include "vecto/core/particles_3d.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace vecto::core {
// What Object Volume births use (4.2): the fill and, for Grid, the lattice spacing in the
// table's own frame. Other Emit From values ignore it and key their tables by `{}`.
struct Particle3DObjectVolume final {
  Particle3DObjectFill fill{Particle3DObjectFill::random_exact};
  float spacing{};
  friend bool operator==(const Particle3DObjectVolume&, const Particle3DObjectVolume&) = default;
};
// The most lattice points a Grid fill may span across its source's bounds.
inline constexpr std::size_t kParticle3DObjectLatticePoints = std::size_t(1) << 22;
// Closed meshes in a table's reference pose: every table vertex's position and part, and the
// triangles by table vertex with the closed surface (group) each belongs to. Each group is
// filled on its own and the fills are joined, so overlapping meshes count once.
struct Particle3DVolumeMesh final {
  std::vector<std::array<double, 3>> positions;
  std::vector<std::uint32_t> parts;
  std::vector<std::array<std::uint32_t, 3>> triangles;
  std::vector<std::uint32_t> groups;
};
// The Volume part of a kind-3 table (layout in particles_3d_frame.hpp): `count` entries, of
// which the first `fast` lie in cells whose centre is inside (all of them for Random Fast and
// Grid), the section the entries refer to, and the centroid of the samples.
struct Particle3DVolumeWords final {
  std::uint32_t count{}, fast{};
  std::vector<std::uint32_t> entries, section;
  std::array<double, 3> centre{};
};
// Voxelises `mesh` (about 2^18 cells across its bounds) and lists the Volume entries of
// `volume`'s fill, each bound to a nearby vertex of the mesh it lies in so births follow that
// vertex's pose. nullopt when nothing is inside; throws when the words would exceed
// `maximum_bytes` or a Grid spans more than kParticle3DObjectLatticePoints points.
[[nodiscard]] std::optional<Particle3DVolumeWords> particle_3d_volume_words(const Particle3DVolumeMesh& mesh,
    const Particle3DObjectVolume& volume, std::size_t maximum_bytes);
} // namespace vecto::core
