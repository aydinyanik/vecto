#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>

namespace vecto::core {
void apply_physics_poses(Document& sampled, const Document& authored,
                         const std::vector<PhysicsPose>& poses, std::vector<Uuid>& changed) {
  // Animation has already populated this disposable snapshot. Override only
  // accepted physical poses; bypassed/unsupported owners retain sampled intent.
  for (const auto& tag : authored.physics.rigid_bodies()) {
    auto* transform = sampled.mutable_transform(tag.owner);
    const auto* original = authored.transform_of(tag.owner);
    if (!transform || !original) continue;
    TransformIntent target = *transform;
    const auto pose = std::ranges::find(poses, tag.owner, &PhysicsPose::owner);
    if (pose != poses.end()) {
      const auto* board = authored.owning_artboard(tag.owner);
      const auto parent = authored.parent_of(tag.owner);
      if (board) {
        const auto parent_world = parent ? sampled.world_matrix(*parent)
            : std::optional{affine_from(board->transform)};
        const auto parent_inverse = parent_world ? inverse(*parent_world) : std::nullopt;
        if (parent_inverse) {
          const auto matrix = compose(*parent_inverse,
              compose(affine_from(board->transform), pose->artboard_matrix));
          target.affine = std::array<double,6>{matrix.a,matrix.b,matrix.c,matrix.d,matrix.tx,matrix.ty};
          target.animation_space.reset(); // The physical pose already includes the complete local mapping.
          target.prefixes.clear();
        }
      }
    }
    if (*transform != target) {
      *transform = target;
      if (std::ranges::find(changed, tag.owner) == changed.end()) changed.push_back(tag.owner);
    }
  }
}
} // namespace vecto::core
