// Joint placement in Setup Mode and the template joint guide (rigging Stage 11d).
#include "vecto/core/drawing_layer_commands.hpp"

#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
constexpr double kDegrees = 180.0 / std::numbers::pi;

std::optional<AffineTransform> parent_space(const Document& doc, const Uuid& id) {
  if (const auto parent = doc.parent_of(id); parent && doc.find_group(*parent)) return doc.world_matrix(*parent);
  const auto* board = doc.owning_artboard(id);
  return board ? std::optional{affine_from(board->transform)} : std::nullopt;
}
}  // namespace

std::vector<RigJoint> DrawingLayerCommands::rig_joints() const {
  const auto& doc = editor_.session_.document;
  std::vector<RigJoint> joints;
  // A Bone joined on its parent's tip shares that joint: moving it moves the parent's tip
  // and the joined Bones stay attached (sync_rig_setup). Other bases, such as branches on
  // a parent's base, are their own joints and move only their Bone.
  for (const auto& group : doc.groups()) {
    if (!group.bone || !doc.effective_visibility(group.id)) continue;
    const auto parent = doc.parent_of(group.id);
    const auto* parent_bone = parent ? bone_of(doc, *parent) : nullptr;
    const bool joined = parent_bone && std::hypot(group.transform.position.x - parent_bone->length,
                                                  group.transform.position.y) < 1e-6 * std::max(1.0, parent_bone->length);
    if (!joined) joints.push_back({group.id, false});
    joints.push_back({group.id, true});
  }
  return joints;
}

std::optional<Point> DrawingLayerCommands::rig_joint_world(const RigJoint& joint) const {
  const auto& doc = editor_.session_.document;
  const auto* bone = bone_of(doc, joint.bone);
  const auto world = doc.world_matrix(joint.bone);
  if (!bone || !world) return std::nullopt;
  return transform_point(*world, joint.tip ? Point{bone->length, 0} : Point{});
}

ActionResult DrawingLayerCommands::begin_rig_joint_move(const RigJoint& joint) {
  if (!rig_setup_mode()) return failure("Turn on Setup Mode to place joints");
  if (editor_.session_.transaction) return failure("Finish the active edit before moving a joint");
  if (!bone_of(editor_.session_.document, joint.bone)) return failure("The joint's Bone is gone");
  if (const auto selected = editor_.session.set_selection(joint.bone); !selected.ok) return selected;
  if (const auto opened = editor_.session.begin_transaction("Move Joint"); !opened.ok) return opened;
  rig_joint_move_ = joint;
  return {true, {}};
}

ActionResult DrawingLayerCommands::update_rig_joint_move(Point world) {
  const auto& transaction = editor_.session_.transaction;
  if (!rig_joint_move_ || !transaction || transaction->captured_targets != std::vector<Uuid>{rig_joint_move_->bone})
    return failure("No joint is being moved");
  auto& doc = editor_.session_.document;
  const auto id = rig_joint_move_->bone;
  const auto space = parent_space(doc, id);
  const auto inverse_space = space ? inverse(*space) : std::nullopt;
  const auto* group = doc.find_group(id);
  if (!inverse_space || !group || !group->bone) return failure("The Bone's parent space is singular");
  auto value = *group;
  auto& transform = value.transform;
  const double scale = std::abs(transform.scale.x) > 1e-9 ? transform.scale.x : 1.0;
  const auto local = transform_point(*inverse_space, world);
  // A tip follows the pointer from a fixed base; a base moves with the tip held.
  const double turn = transform.rotation / kDegrees;
  const Point tip = rig_joint_move_->tip ? local
      : Point{transform.position.x + std::cos(turn) * value.bone->length * scale,
              transform.position.y + std::sin(turn) * value.bone->length * scale};
  const Point base = rig_joint_move_->tip ? transform.position : local;
  const Point along{tip.x - base.x, tip.y - base.y};
  const double length = std::hypot(along.x, along.y) / std::abs(scale);
  if (!(length >= 1) || length > kMaximumBoneLength) return {true, {}};
  transform.position = base;
  transform.rotation = std::atan2(along.y, along.x) * kDegrees + (scale < 0 ? 180.0 : 0.0);
  transform.affine.reset();
  value.bone->length = length;
  value.bone->rest = {transform.position, transform.rotation};
  if (!doc.replace_group(id, std::move(value))) return failure("The Bone could not be updated");
  editor_.evaluate();
  return {true, {}};
}

ActionResult DrawingLayerCommands::stream_rig_root_follow(const Uuid& root, Point world) {
  auto& transaction = editor_.session_.transaction;
  if (!transaction) return failure("streamed property edits require an active transaction");
  const auto captured = [&](const Uuid& id) {
    return std::ranges::find(transaction->captured_targets, id) != transaction->captured_targets.end();
  };
  const auto& shown = editor_.session.evaluated_document();
  const auto* transform = shown.transform_of(root);
  const auto root_world = shown.world_matrix(root);
  const auto space = parent_space(shown, root);
  const auto* children = shown.children_of(root);
  if (!captured(root) || !transform || !root_world || !space) return failure("The Bone is not part of the active edit");
  // Turn the root about its base so its tip points at the pointer.
  const Point base = transform_point(*root_world, {});
  const double now = std::atan2(root_world->b, root_world->a), wanted = std::atan2(world.y - base.y, world.x - base.x);
  const double turn = std::remainder(wanted - now, 2 * std::numbers::pi);
  const double handed = space->a * space->d - space->b * space->c < 0 ? -1.0 : 1.0;
  auto turned = *transform;
  turned.rotation += handed * turn * kDegrees;
  turned.affine.reset();
  const auto inverse_root = inverse(compose(*space, affine_from(turned)));
  if (!inverse_root) return failure("The Bone space is singular");
  // Its children keep their world placement (those joined at its tip only their direction).
  std::vector<std::pair<Uuid, std::vector<PropertyEdit>>> edits;
  const double length = bone_of(shown, root)->length;
  if (children)
    for (const auto& child : *children) {
      const auto* local = shown.transform_of(child);
      const auto child_world = shown.world_matrix(child);
      if (!local || !child_world || !captured(child)) continue;
      const auto next = decompose(compose(*inverse_root, *child_world), local->origin);
      if (!next) continue;
      const bool joined = bone_of(shown, child) &&
                          std::hypot(local->position.x - length, local->position.y) <= 1e-6 * std::max(1.0, length);
      std::vector<PropertyEdit> values{{std::string(kTransformRotation), next->rotation}};
      if (!joined) {
        values.push_back({std::string(kTransformPositionX), next->position.x});
        values.push_back({std::string(kTransformPositionY), next->position.y});
      }
      edits.emplace_back(child, std::move(values));
    }
  editor_.evaluation_.defer_playback_retention();
  if (const auto result = editor_.apply_edits({{std::string(kTransformRotation), turned.rotation}}, {root}); !result.ok)
    return result;
  for (const auto& [id, values] : edits)
    if (const auto result = editor_.apply_edits(values, {id}); !result.ok) return result;
  transaction->position_feedback_excluded = true;
  return {true, {}};
}

const RigGuide* DrawingLayerCommands::rig_guide() const noexcept {
  return rig_guide_ && editor_.session_.document.contains_node(rig_guide_->rig) ? &*rig_guide_ : nullptr;
}

ActionResult DrawingLayerCommands::bind_rig_guide() {
  const auto* guide = rig_guide();
  if (!guide) return failure("No fitted template is waiting to bind");
  const auto& doc = editor_.session_.document;
  std::vector<Uuid> selection;
  for (const auto& id : guide->artwork)
    if (doc.contains_node(id)) selection.push_back(id);
  if (selection.empty()) return failure("The fitted artwork is gone");
  // Every Bone of the rig: branches bind Weighted with automatic weights.
  const auto add_bones = [&](auto&& self, const Uuid& id) -> void {
    if (bone_of(doc, id)) selection.push_back(id);
    if (const auto* children = doc.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  add_bones(add_bones, guide->rig);
  rig_guide_.reset();
  editor_.session_.selection = {selection, selection.back(), selection.back()};
  return bind_to_bones();
}

}  // namespace vecto::core
