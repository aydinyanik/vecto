#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/deformer_target_animation.hpp"
#include "vecto/core/grid_warp_animation.hpp"
#include "vecto/core/time_field_dependencies.hpp"
#include "transform_validation.hpp"

#include <span>

// One validation predicate per node type, shared by the single-object
// replace_X setter, the plural replace_Xs setter and replace_parameter_batch so
// the three paths cannot drift apart. `found` is the current node or null.
namespace vecto::core::detail {

template <typename Intent>
[[nodiscard]] bool same_hierarchy(const Intent& replacement, const Intent* found) noexcept {
  return found && replacement.parent == found->parent && replacement.children == found->children;
}

[[nodiscard]] inline bool valid_text_replacement(const TextIntent& replacement,
                                                 const TextIntent* found) noexcept {
  return same_hierarchy(replacement, found) && valid_text_intent(replacement);
}

[[nodiscard]] inline bool valid_bend_replacement(const Document& document,
                                                 const BendIntent& replacement,
                                                 const BendIntent* found) {
  return same_hierarchy(replacement, found) && valid_deformer_intent(replacement) &&
         valid_deformer_target_animation(document, replacement) &&
         valid_grid_warp_animation(document, replacement);
}

// True when the replacement changes deformed geometry rather than only paint.
[[nodiscard]] inline bool bend_geometry_changed(const BendIntent& before, const BendIntent& after) {
  const bool geometry_before = deformer_targets_geometry(before.targets);
  if (geometry_before != deformer_targets_geometry(after.targets)) return true;
  if (!geometry_before) return false;
  auto normalized_before = before;
  auto normalized_after = after;
  normalized_before.targets = DeformerTargets::geometry;
  normalized_after.targets = DeformerTargets::geometry;
  return normalized_before != normalized_after;
}

[[nodiscard]] inline bool valid_boolean_intent(const BooleanIntent& value) noexcept {
  return finite_invertible_transform(value.transform) && is_uuid_v7(value.id.text());
}

[[nodiscard]] inline bool valid_boolean_replacement(const BooleanIntent& replacement,
                                                    const BooleanIntent* found) noexcept {
  return same_hierarchy(replacement, found) && valid_boolean_intent(replacement);
}

[[nodiscard]] inline bool valid_primitive_replacement(const PrimitiveIntent& replacement,
                                                      const PrimitiveIntent* found) noexcept {
  return same_hierarchy(replacement, found) && replacement.kind == found->kind &&
         valid_primitive_intent(replacement);
}

// Structural path checks. replace_path additionally assigns point ids and
// rejects topology that orphans path-point animation tracks.
[[nodiscard]] inline bool valid_path_replacement(const PathIntent& replacement,
                                                 const PathIntent* found) noexcept {
  return same_hierarchy(replacement, found) && valid_path_intent(replacement);
}

[[nodiscard]] inline bool valid_effector_replacement(const EffectorIntent& replacement,
                                                     const EffectorIntent* found) noexcept {
  return same_hierarchy(replacement, found) && valid_effector_intent(replacement);
}

// `batch` lets time-field references resolve against sibling replacements.
[[nodiscard]] inline bool valid_field_replacement(const Document& document,
                                                  const FieldIntent& replacement,
                                                  const FieldIntent* found,
                                                  std::span<const FieldIntent> batch = {}) noexcept {
  return same_hierarchy(replacement, found) && valid_field_intent(replacement) &&
         valid_time_field_reference(document, replacement, batch);
}

} // namespace vecto::core::detail
