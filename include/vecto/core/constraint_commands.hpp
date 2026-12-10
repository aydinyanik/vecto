#pragma once
// Constraint tag commands (docs/features/constraints.md): adding tags with a picked
// target, the tag stack, targets, offsets and keyed edits of tag values.
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/object_constraint.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

// Dragging a handle of a channel that a constraint fully controls edits that tag's
// target offset instead of the hidden authored value.
struct ConstraintHandleDrag final {
  Uuid tag;
  ConstraintTarget start;          // the target entry, offsets at the drag's start
  ObjectConstraintKind kind{ObjectConstraintKind::transform};
  AffineTransform world_to_offset;  // linear map of a world delta into offset units
  Point origin;                    // the owner's pivot in its own coordinates
  double share{1};                 // total weight / this target's weight
  double rotation_sign{1};         // -1 when the owner appears mirrored
};

// What a Parent tag's owner follows on the displayed frame: one target entry, its own
// hierarchy parent (no target: the tag off), or a blend of several.
struct ConstraintSpace final {
  std::optional<Uuid> target;
  bool blended{};
};

// Owned by Editor as `constraints`; borrows the owning Editor, which outlives it.
class ConstraintCommands final {
 public:
  explicit ConstraintCommands(EditorCore& editor) noexcept : editor_(editor) {}
  ConstraintCommands(const ConstraintCommands&) = delete;
  ConstraintCommands& operator=(const ConstraintCommands&) = delete;

  // Common tag identity operations include constraint and Material tags.
  [[nodiscard]] std::optional<Uuid> tag_owner(const Uuid& tag) const;
  [[nodiscard]] AnimationPropertyAddress enabled_address(const Uuid& tag) const;

  // Selected objects that can receive a tag.
  [[nodiscard]] std::vector<Uuid> eligible_owners() const;
  // Adds a tag with one empty target to every eligible selected object, as one undo
  // step, and selects the new tags; the Attributes sampler assigns the target. A Spring
  // Chain goes on each selected Bone, ending where its line of child Bones branches or
  // stops; two selected Bones of one chain give a single tag its root and end.
  ActionResult add_tags(ObjectConstraintKind kind);
  ActionResult remove_tags(const std::vector<Uuid>& tags);
  // Moves a tag within its owner's stack.
  ActionResult move_tag(const Uuid& tag, std::size_t index);
  // Moves (or copies) a tag to the end of another object's stack.
  ActionResult transfer_tag(const Uuid& tag, const Uuid& destination, bool copy);
  ActionResult rename_tag(const Uuid& tag, std::string name);
  // Retargets one target entry, capturing offsets that keep the owner where it is;
  // its weight and offset animation stay. Empty clears it.
  ActionResult set_target(const Uuid& tag, const Uuid& entry, const Uuid& object);
  // Creates a Null right after the owner and assigns it to target `entry`, holding the
  // pose (one undo step): on the owner's pivot, or ahead along its +X axis for Aim and
  // Distance, so neither starts degenerate. Path Follow and Attach need a curve instead.
  ActionResult create_target(const Uuid& tag, const Uuid& entry);
  ActionResult add_target(const Uuid& tag, const Uuid& object);
  // Attach: pins one target entry to a Point Selection tag of its curve (empty pins the
  // nearest point), keeping the owner where it is.
  ActionResult set_target_selection(const Uuid& tag, const Uuid& entry, const Uuid& selection);
  // Sets (empty clears) an IK Chain tag's End Target, or its Bend Target when `bend`.
  ActionResult set_ik_target(const Uuid& tag, bool bend, const Uuid& object);
  // Sets a Spring Chain tag's End Bone, a descendant Bone of its root (empty: the root alone).
  ActionResult set_chain_end(const Uuid& tag, const Uuid& bone);
  ActionResult remove_target(const Uuid& tag, const Uuid& entry);
  // Switches Transform and Parent tags fully on or off without a jump, as one undo
  // step: on captures offsets that hold the current pose, then sets Strength 100%;
  // off matches the owner's own transform to the current pose, then sets Strength 0%.
  // Keys are written where tracks are active or Auto Key is on. IK Chains switch
  // with DrawingLayerCommands::switch_rig_chain.
  ActionResult switch_tags(const std::vector<Uuid>& tags, bool on);
  // Makes `entry` the tag's only weighted target, capturing its offset so the pose
  // holds, at full Strength. One undo step.
  ActionResult switch_target(const Uuid& tag, const Uuid& entry);
  // Space switching (painting-and-animation.md Stage 10d) on a Parent tag: follow the
  // target `entry`, or the owner's own parent when empty, without a jump, as one undo
  // step. While animating, the switch keys Step values at the current frame and holds
  // the previous space on the frame before.
  [[nodiscard]] ConstraintSpace space(const Uuid& tag) const;
  ActionResult switch_space(const Uuid& tag, const Uuid& entry);
  // Captures offsets that keep each tag's owner where it currently is, or resets them.
  ActionResult set_offsets(const std::vector<Uuid>& tags);
  ActionResult reset_offsets(const std::vector<Uuid>& tags);
  // Edits constraint_tag.* values: keys when the track is enabled or Auto Key is on,
  // otherwise the authored base. One undo step unless a transaction is open.
  ActionResult edit_properties(const std::vector<PropertyEdit>& edits, std::string label = "Edit Constraint");
  // The same edits as one step of a larger command, which records the history.
  ActionResult apply_properties(const std::vector<PropertyEdit>& edits);

  // The tag offset a move (rotate) handle drag of `owner` edits, if the last applied
  // tag that moves (rotates) it controls both position axes (rotation) at full Strength.
  [[nodiscard]] std::optional<ConstraintHandleDrag> position_drag(const Uuid& owner) const;
  [[nodiscard]] std::optional<ConstraintHandleDrag> rotation_drag(const Uuid& owner) const;
  // Likewise for the origin-circle scale gesture (both scale axes).
  [[nodiscard]] std::optional<ConstraintHandleDrag> scale_drag(const Uuid& owner) const;
  ActionResult drag_position(const ConstraintHandleDrag&, Point world_delta);
  // Rotates the owner by `degrees` about its pivot.
  ActionResult drag_rotation(const ConstraintHandleDrag&, double degrees);
  // Scales the owner uniformly by `factor` about its pivot.
  ActionResult drag_scale(const ConstraintHandleDrag&, double factor);

  // Poses tags (rig_poses.hpp; painting-and-animation.md Stage 10c), one undo step each.
  // Capture, Update and Set Neutral read the rig's keyed values at the current frame;
  // returning the rig to Neutral or applying a pose edits its values like Attributes
  // edits do (keys where tracks are active or Auto Key is on).
  // Stores the values that differ from Neutral as a new pose (weight 0), then returns
  // the rig to Neutral. Values new to the hierarchy join Neutral.
  ActionResult capture_pose(const Uuid& tag, std::string name = {});
  // Folds the rig's offsets from Neutral into the pose, divided by the pose's effective
  // weight so the displayed pose holds, then returns the rig to Neutral.
  ActionResult update_pose(const Uuid& tag, const Uuid& pose);
  // Adds the pose to the rig's values (`amount` of its change from Neutral; Step values
  // switch from amount 0.5), the animator's one-shot apply.
  ActionResult apply_pose(const Uuid& tag, const Uuid& pose, double amount = 1);
  ActionResult reset_to_neutral(const Uuid& tag);
  // Recaptures Neutral from the rig's current values; poses keep their values.
  ActionResult set_neutral(const Uuid& tag);
  ActionResult duplicate_pose(const Uuid& tag, const Uuid& pose);
  // A new pose for the other side (Stage 11a): each value moves to its object's left/
  // right partner by name, reflected; objects without a partner mirror in place.
  ActionResult mirror_pose(const Uuid& tag, const Uuid& pose);
  // A Slider control named after the pose, beside the tag's owner, whose value drives
  // the pose's weight through Link Property. One undo step; selects the Slider.
  ActionResult add_pose_slider(const Uuid& tag, const Uuid& pose);
  ActionResult rename_pose(const Uuid& tag, const Uuid& pose, std::string name);
  ActionResult remove_pose(const Uuid& tag, const Uuid& pose);
  ActionResult move_pose(const Uuid& tag, const Uuid& pose, std::size_t index);

  ActionResult select_tags(std::vector<Uuid> tags);
  // Selected tags whose owners are selected, in selection order.
  [[nodiscard]] std::vector<Uuid> selected_tags() const;

 private:
  ActionResult apply_edits(const std::vector<PropertyEdit>& edits, const std::string* history_label);
  // Replaces a Poses tag's values as one undo step, then sets `writes` on the rig.
  ActionResult commit_poses(const Uuid& tag, RigPoseSet poses, const std::vector<RigPoseValue>& writes,
                            std::string label);
  EditorCore& editor_;
};

}  // namespace vecto::core
