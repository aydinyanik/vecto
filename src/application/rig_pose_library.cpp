// Pose library (DrawingLayerCommands::apply_library_pose; rigging Stage 11b): a pose saved
// to the Asset Library applies to another character by object names.
#include "vecto/core/drawing_layer_commands.hpp"

#include "rig_pose_capture.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_name_match.hpp"
#include "vecto/core/rig_poses.hpp"

#include <algorithm>

namespace vecto::core {

ActionResult DrawingLayerCommands::apply_library_pose(const Document& source, bool mirrored, double amount) {
  if (editor_.session_.transaction) return {false, "Finish the active edit before applying a pose"};
  // The asset's pose: the first Poses tag's strongest pose.
  const ConstraintTag* tag{};
  Uuid root;
  for (const auto& stack : source.object_constraints.all())
    for (const auto& entry : stack.tags)
      if (!tag && entry.kind == ObjectConstraintKind::poses && !entry.poses.poses.empty()) {
        tag = &entry;
        root = stack.owner;
      }
  if (!tag) return {false, "This library asset holds no pose"};
  const auto& pose = *std::ranges::max_element(tag->poses.poses, {}, &RigPose::weight);
  auto changes = rig_pose_changes(tag->poses, pose);
  if (mirrored) changes = mirror_rig_pose_changes(source, rig_pose_scope(source, root), changes);
  // The selection and its descendants receive the pose, matched by name (then by parent name).
  const auto& doc = editor_.session_.document;
  std::vector<Uuid> scope;
  for (const auto& selected : doc.hierarchy_roots(editor_.session_.selection.ordered))
    for (const auto& id : rig_pose_scope(doc, selected)) scope.push_back(id);
  const RigNameMatcher matcher(doc, scope);
  if (matcher.empty()) return {false, "Select the character (or the parts) to pose"};
  const auto match = [&](const Uuid& id) { return matcher.match(source, id).match; };
  auto keyed = doc;
  apply_animation_samples(keyed, sample_animation_frame(doc, editor_.timeline_.current_frame), keyed.mutation_revision() + 1, {});
  std::vector<RigPoseValue> writes;
  std::size_t missing = 0;
  for (const auto& change : changes) {
    const auto target = match(change.owner);
    if (!target) {
      ++missing;
      continue;
    }
    auto moved = change.change;
    if (change.property == kDrawingShow) {
      // The target layer's drawing of the same name.
      const auto& drawing = std::get<std::string>(change.change);
      if (!drawing.empty()) {
        const auto name = source.name_of(Uuid{drawing});
        const auto* children = doc.children_of(*target);
        const auto same = children ? std::ranges::find_if(*children, [&](const Uuid& child) { return doc.name_of(child) == name; })
                                   : std::vector<Uuid>::const_iterator{};
        if (!children || same == children->end()) {
          ++missing;
          continue;
        }
        moved = same->text();
      }
    }
    const auto base = animation_base_value(keyed, *target, change.property);
    if (!base) {  // e.g. path points, whose anchors differ between characters
      ++missing;
      continue;
    }
    const auto value = apply_rig_pose_change(change.property, *base, moved, amount, change.additive);
    if (value && rig_pose_value_differs(*value, *base)) writes.push_back({*target, change.property, std::move(*value)});
  }
  if (writes.empty())
    return {false, missing == changes.size() ? "No selected object has the names the pose uses"
                                             : "The selection already shows this pose"};
  const auto before = editor_.snapshot();
  if (auto result = write_rig_values(editor_, writes); !result.ok) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  }
  editor_.push_history(mirrored ? "Apply Mirrored Pose" : "Apply Pose", before);
  return {true, missing ? std::to_string(missing) + " of the pose's values found no matching object" : std::string{}};
}

}  // namespace vecto::core
