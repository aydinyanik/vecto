#pragma once
// Live rig symmetry (docs/features/painting-and-animation.md section 11, Stage 11d):
// stored left/right pairs whose edits mirror onto each other in the same transaction.
// Paired authoring only: evaluation never reads a partner.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/rig_mirror.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace vecto::core {
class Document;

enum class RigSymmetryKind : std::uint8_t {
  mirror,   // reflected across `reflection` in the parent space (rig_mirror_frame decides how)
  carried,  // inside mirrored leaf artwork, whose flip carries it: the same local values
};

struct RigSymmetryPair final {
  Uuid first, second;
  RigSymmetryKind kind{RigSymmetryKind::mirror};
  RigReflection reflection{};  // mirror pairs, in the parent space of both
  friend bool operator==(const RigSymmetryPair&, const RigSymmetryPair&) = default;
};

// Borrows its Document, reached as `document.rig_symmetry`. Each node is in at most one pair.
class RigSymmetryFamily final {
 public:
  explicit RigSymmetryFamily(Document& document) noexcept : document_(document) {}
  RigSymmetryFamily(const RigSymmetryFamily&) = delete;
  RigSymmetryFamily& operator=(const RigSymmetryFamily&) = delete;
  [[nodiscard]] const std::vector<RigSymmetryPair>& all() const noexcept;
  [[nodiscard]] const RigSymmetryPair* pair_of(const Uuid&) const noexcept;
  [[nodiscard]] std::optional<Uuid> partner_of(const Uuid&) const noexcept;
  // Pairs two distinct nodes, replacing their earlier pairs; false for a missing node
  // or a non-finite reflection.
  [[nodiscard]] bool pair(RigSymmetryPair);
  // Removes the pair holding the node; false when it has none.
  bool unpair(const Uuid&);
  // Deletion cleanup: drops pairs with an erased side.
  void erase_references(const std::function<bool(const Uuid&)>& erased);

 private:
  Document& document_;
};

}  // namespace vecto::core
