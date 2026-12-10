#include "vecto/core/alembic_hierarchy.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/layout.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
bool alembic_parenting(const Document& doc, std::span<const Uuid> ids, const HierarchyTarget& target) {
  if (target.parent && alembic_ancestor(doc, *target.parent)) return true;
  return std::ranges::any_of(ids, [&](const auto& id) { return alembic_ancestor(doc, id); });
}
std::optional<TransformIntent> alembic_reparent_local(const Document& doc, const Uuid& id, const HierarchyTarget& target) {
  const auto* original = doc.transform_of(id);
  const auto* board = doc.owning_artboard(id);
  const auto* destination = doc.find_artboard(target.artboard);
  auto world = spatial_world(doc, id);
  const auto parent = target.parent ? spatial_world(doc, *target.parent) : std::optional{SpatialMatrix{}};
  const auto inv = parent ? inverse(*parent) : std::nullopt;
  if (!original || !original->spatial.enabled || !board || !destination || !world || !inv ||
      layout_managed(doc, id) || (target.parent && layout_of(doc, *target.parent))) return {};
  if (board->id != destination->id && !target.preserve_artboard_coordinates) {
    const auto to = inverse(affine_from(destination->transform));
    if (!to) return {};
    world = compose(spatial_matrix(compose(*to, affine_from(board->transform))), *world);
  }
  const auto local = compose(*inv, *world);
  const auto input_inverse = inverse(spatial_matrix(transform_input_matrix(*original)));
  if (!input_inverse) return {};
  const auto matrix = compose(*input_inverse, local);
  auto rotation = matrix;
  std::array<double, 3> scales{};
  for (unsigned c = 0; c < 3; ++c) {
    scales[c] = std::hypot(matrix.m[c], matrix.m[4+c], matrix.m[8+c]);
    if (scales[c] < 1e-10) return {};
    for (unsigned r = 0; r < 3; ++r) rotation.m[4*r+c] /= scales[c];
  }
  const auto& r = rotation.m;
  const double determinant = r[0]*(r[5]*r[10]-r[6]*r[9])-r[1]*(r[4]*r[10]-r[6]*r[8])+r[2]*(r[4]*r[9]-r[5]*r[8]);
  if (determinant < 0) { scales[2] = -scales[2]; for (unsigned row = 0; row < 3; ++row) rotation.m[row*4+2] *= -1; }
  if (!rigid(rotation)) return {}; // Shear must not be approximated by authored Euler/TRS.
  auto result = *original;
  result.affine.reset();
  const double degrees = 180 / std::numbers::pi;
  const double y = std::asin(std::clamp(-r[8], -1., 1.));
  result.spatial.rotation_y = y * degrees;
  result.spatial.rotation_x = std::abs(std::cos(y)) > 1e-8 ? std::atan2(r[9], r[10]) * degrees : 0;
  result.rotation = (std::abs(std::cos(y)) > 1e-8 ? std::atan2(r[4], r[0]) : std::atan2(-r[1], r[5])) * degrees;
  result.scale = {scales[0], scales[1]}; result.spatial.scale_z = scales[2];
  const auto position = matrix.map({result.origin.x, result.origin.y, result.spatial.origin_z});
  result.position = {position.x, position.y}; result.spatial.position_z = position.z;
  const auto reproduced = spatial_matrix(result);
  for (unsigned i = 0; i < 16; ++i)
    if (std::abs(reproduced.m[i] - local.m[i]) > 1e-8 * std::max(1., std::abs(local.m[i]))) return {};
  return result;
}
std::string alembic_parenting_reason(const Document& doc, std::span<const Uuid> ids, const HierarchyTarget& target, double frame) {
  const auto sampled = sampled_document_at_frame(doc, frame, doc.mutation_revision(), {});
  for (const auto& id : ids) {
    if (doc.parent_of(id) == target.parent && doc.owning_artboard(id)->id == target.artboard) continue;
    for (const auto& track : doc.base_animation_tracks())
      if (track.owner == id && track.property.starts_with("transform.") && !track.keys.empty())
        return "Fixed 3D compensation around native transform curves is unavailable; use Keep Local Animation";
    for (const auto& start : {std::optional{id}, target.parent})
      for (auto node = start; node; node = doc.parent_of(*node))
        if (doc.physics.rigid_body(*node) || doc.physics.rope(*node) || doc.physics.physics_bake(*node) || doc.attachments.attachment_tag(*node))
          return "Current-pose compensation is unavailable for physics or attachment-driven spaces";
    if (!alembic_reparent_local(sampled, id, target))
      return "Current 3D pose is not representable by native TRS; use Keep Local Animation";
  }
  return {};
}
} // namespace vecto::core
