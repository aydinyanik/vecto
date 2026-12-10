#pragma once
// Constraint target offsets that hold an owner's pose (docs/features/constraints.md 5):
// Keep Offset on assignment, Set Offset, Switch to Constraint and the target pin.
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/object_constraint_pass.hpp"

#include <optional>
#include <vector>

namespace vecto::core {
class EditorCore;

// The offsets that make `target` reproduce the world pose `pose` of `owner`, in the
// tag's channel space. Aim, Path Follow and Attach measure against the target's frame
// in `state` (the tag as last solved, or a preview); other kinds need no state.
[[nodiscard]] std::optional<ConstraintTarget> held_offset(const Document& shown, const Uuid& owner,
                                                          const AffineTransform& pose, const ConstraintTag&,
                                                          const ConstraintTarget&, const ConstraintTagState* state);

// The five offset edits that store `held` on its tag's target entry.
void offset_edits(std::vector<PropertyEdit>& edits, const Uuid& tag, const ConstraintTarget& held);

// The tag solved on the displayed frame as if the owner's stack were `tags`, at zero
// Strength: its incoming pose and target frames. Empty when the stack is invalid.
[[nodiscard]] std::optional<ConstraintTagState> preview_constraint_tag(const EditorCore&, const Uuid& owner,
                                                                       const std::vector<ConstraintTag>& tags,
                                                                       const Uuid& tag);

// Switch to Direct and the Own Hierarchy Parent space: the own transform channels of
// `owner` that keep its world after the last of its `switched` tags once those tags
// pass through, accounting for the owner's other tags (so later tags see the pose they
// see now). Rotation stays within half a turn of the current value. Empty when the
// owner has no switched tag or the pose has no channel form.
[[nodiscard]] std::optional<TransformIntent> direct_transform(const EditorCore&, const Uuid& owner,
                                                              const std::vector<Uuid>& switched);

// Attach on bound artwork: the pin under the pivot of `owner` at `pose`, on the shown
// part of `target` that Rig Bindings deform there, or on the outline point of such a
// part nearest the pivot. Empty when no bound part of the target is shown or the
// point cannot be traced back to rest (a crease).
[[nodiscard]] std::optional<ConstraintPin> attach_pin(const EditorCore&, const Uuid& owner, const AffineTransform& pose,
                                                      const Uuid& target);

// Distance: the distance from `pose`'s pivot to the weighted pivot of the tag's targets
// in `state`, if any target is resolved.
[[nodiscard]] std::optional<double> held_distance(const Document& shown, const Uuid& owner, const AffineTransform& pose,
                                                  const ConstraintTag&, const ConstraintTagState& state);
// Re-captures one target entry of `tag` (inside the owner's stack `tags`) so the owner
// stays where it is now: its pose after the tag when the tag applies, else before it.
// Path Follow snaps onto its curve instead.
void hold_pose(const EditorCore&, const Uuid& owner, std::vector<ConstraintTag>& tags, ConstraintTag& tag,
               ConstraintTarget& target);
// Points `target` at `object` (clearing an Attach pin set for another object) and holds the pose.
void retarget(const EditorCore&, const Uuid& owner, std::vector<ConstraintTag>& tags, ConstraintTag& tag,
              ConstraintTarget& target, const Uuid& object);
}  // namespace vecto::core
