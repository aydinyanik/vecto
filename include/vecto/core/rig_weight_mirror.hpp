#pragma once
#include "vecto/core/canonical_path.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace vecto::core {
class Document;
struct RigBindingIntent;
struct RigPartWeights;

// How a Weighted binding mirrors, in the binding's space: across the vertical line
// through its root Bone at bind (the middle of several roots), each Bone onto its partner.
struct RigWeightMirror final {
  double axis{};
  // Per route Bone: its partner's route index, itself for a Bone on the line, or none.
  std::vector<std::optional<std::size_t>> partners;
  [[nodiscard]] Point reflect(Point point) const noexcept { return {2 * axis - point.x, point.y}; }
};

// Make Symmetric and Mirror Rig pairs come first; any other Bone pairs with the Bone
// nearest its mirrored position, since a rig's names need not tell its sides apart.
[[nodiscard]] RigWeightMirror rig_weight_mirror(const Document& document, const RigBindingIntent& binding);

// True where `part` has artwork at `rest` (the binding's space).
[[nodiscard]] bool rig_part_covers(const RigPartWeights& part, Point rest);

// Where the binding shows the rest point `rest`, posed, in world space.
[[nodiscard]] std::optional<Point> rig_weight_posed_point(const Document& sampled, const Uuid& binding, const Uuid& part,
                                                          Point rest);
}  // namespace vecto::core
