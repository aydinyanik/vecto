#pragma once
// Reading a Poses tag's scope for capture, and moving pose changes to the other side
// (rig_pose_editor.cpp, rig_pose_mirror.cpp).
#include "vecto/core/action_result.hpp"
#include "vecto/core/rig_poses.hpp"

#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
class EditorCore;

// Every poseable value of `root`'s hierarchy at the current frame, keyed but without
// graph writes or poses: the rig's own (direct) values.
[[nodiscard]] std::vector<RigPoseValue> keyed_pose_values(const EditorCore&, const Uuid& root);

// Sets each value on the rig like an Attributes edit (keys where tracks are active or
// Auto Key is on), without recording history. Stops at the first refused edit.
[[nodiscard]] ActionResult write_rig_values(EditorCore&, const std::vector<RigPoseValue>& writes);

// Changes moved to the other side (rigging Stage 11a): each object's left/right partner
// in `scope` by name (rig_mirror.hpp), or the object itself without one; positions and
// rotations reflect across the world vertical, in the side chain's own frame below a
// sided parent. Shown drawings move to the partner layer's drawing of the same name.
[[nodiscard]] std::vector<RigPoseChange> mirror_rig_pose_changes(const Document& shown, const std::vector<Uuid>& scope,
                                                                 const std::vector<RigPoseChange>& changes);

// Link Property (LINK-001) from a control's value to `address` on `owner`: an ordinary
// link graph tag, identity over the control's range. False when the property cannot be driven.
[[nodiscard]] bool link_property_to_control(Document&, const Uuid& owner, std::string_view address, const Uuid& control);

}  // namespace vecto::core
