#pragma once
// Frame access shared by the constraint pass (object_constraint_pass.cpp) and the
// rig solver (rig_pose_solver.hpp): artboard-relative worlds that include the
// mappings solved so far, and writes to the frame's evaluation-only mappings.
#include "vecto/core/document_value_types.hpp"

#include <optional>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;
struct ArtboardIntent;

class ConstraintFrame final {
 public:
  ConstraintFrame(Document& document, std::unordered_map<Uuid, AffineTransform>& mappings,
                  std::unordered_map<Uuid, double>& stretch)
      : doc(document), rig(mappings), rig_stretch(stretch) {}

  Document& doc;
  std::unordered_map<Uuid, AffineTransform>& rig;  // the frame's mappings, read back by world()
  std::unordered_map<Uuid, double>& rig_stretch;   // every Bone's total length factor

  // A node's matrix in its parent's space, including its mapping.
  [[nodiscard]] AffineTransform local(const Uuid&) const;
  [[nodiscard]] std::optional<AffineTransform> world(const Uuid&);
  [[nodiscard]] std::optional<AffineTransform> parent_world(const Uuid&);
  [[nodiscard]] const AffineTransform* mapping(const Uuid&) const;
  // Replaces a node's mapping; an identity (or empty) mapping is erased.
  void set(const Uuid&, std::optional<AffineTransform>);
  // Prepends `m` to the node's mapping.
  void prepend(const Uuid&, const AffineTransform& m);

 private:
  const ArtboardIntent* board_of(const Uuid& root);
  std::unordered_map<Uuid, const ArtboardIntent*> root_boards_;  // artboard root child -> artboard
  std::vector<AffineTransform> walk_;
};
}  // namespace vecto::core
