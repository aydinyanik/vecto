#pragma once

#include "vecto/core/puppet_solver.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace vecto::core {

// Where a pin at `rest` holds a mesh: inside it, or on its outline within two spacings.
[[nodiscard]] std::optional<PuppetMeshLocation> puppet_pin_location(const PuppetMesh& mesh, Point rest) noexcept;

// One pin of a Mesh binding, generated from the binding's Bones at rest: the pin recipe.
// Vecto generates it (rig_mesh_pins) and the exported file stores it; each frame the pin
// is its rest point pushed through its Bone's rest-to-posed map (pin_from).
struct PuppetPinRecipe final {
  std::uint32_t part{};  // the mesh holding it
  std::uint32_t bone{};
  PuppetPinType type{PuppetPinType::position};
  Point rest{};
  PuppetMeshLocation where;  // puppet_pin_location(mesh, rest)
};

// A pin that moves its rest point by `map` (a Bone's rest-to-posed map); it also takes the
// map's turn and size, so the mesh around a turning pin keeps the Bone's orientation.
// `where` is left for the caller.
[[nodiscard]] PuppetMeshPin pin_from(Point rest, const AffineTransform& map, PuppetPinType type,
                                     double in_front) noexcept;
// The recipe's pin under its Bone's map, located on its mesh.
[[nodiscard]] PuppetMeshPin pin_from(const PuppetPinRecipe& recipe, const AffineTransform& map,
                                     double in_front) noexcept;

// Per-vertex distances along a mesh: from each depth-holding pin, or (spread) from the
// mesh's core. They depend on the rest mesh and the pins' rest points only.
struct PuppetReach final {
  std::vector<std::vector<float>> distance;
};
// Distance along the mesh from each rest point to every vertex.
[[nodiscard]] PuppetReach puppet_reach(const PuppetMesh& mesh, std::span<const Point> rests);
// Per vertex, 0 at each island's core (the point deepest inside it) to 1 at its farthest
// tip, along the mesh (distance[0]): the tie-break that draws limbs and the outer side of
// a crease over what they fold onto.
[[nodiscard]] PuppetReach puppet_spread(const PuppetMesh& mesh);

// Whether the pins holding a mesh (`in_front`, one per holding pin: not Starch, not
// Overlap) set different depths; when they do not, the whole mesh has `in_front[0]` (0
// without pins).
[[nodiscard]] bool puppet_depth_varies(std::span<const double> in_front) noexcept;
// Depth of the artwork each vertex holds: the holding pins' In Front blended by how near
// (along the mesh: `reach`, from puppet_reach of their rest points) each pin is.
void puppet_part_depth(const PuppetMesh& mesh, std::span<const double> in_front, const PuppetReach& reach,
                       double base, std::vector<float>& depth);
// Per vertex: the held depth (`depth`, or `base` when it is empty) plus under one In Front
// step of the spread tie-break; what draw order interpolates.
void puppet_part_order(const PuppetMesh& mesh, std::span<const float> depth, double base, const PuppetReach& spread,
                       std::vector<float>& order);

// One mesh at one frame: solves the enabled `pins` (in the order `system` was built
// with; null `system` or no pins: the rest pose), then holds the placing pins exactly
// where they go. Allocates nothing once `workspace` and `pose` are warm.
void pose_puppet_part(const PuppetMesh& mesh, const PuppetSystem* system, std::span<const PuppetMeshPin> pins,
                      PuppetEngine engine, std::uint32_t refinement, PuppetWorkspace& workspace, PuppetPose& pose,
                      const ParallelRunner& runner = {});
// The hold step alone, for callers that change the solved pose first (Vecto's Jiggle).
void puppet_hold_part(const PuppetMesh& mesh, std::span<const PuppetMeshPin> pins, PuppetPose& pose,
                      std::vector<std::array<Point, 2>>& targets);

}  // namespace vecto::core
