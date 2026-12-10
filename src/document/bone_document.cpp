#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/object_constraint.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {
const BoneIntent* bone_of(const Document& doc, const Uuid& id) noexcept {
  const auto* group = doc.find_group(id);
  return group && group->bone ? &*group->bone : nullptr;
}
BoneIntent* mutable_bone_of(Document& doc, const Uuid& id) noexcept {
  auto* group = doc.mutable_find<GroupIntent>(id);
  return group && group->bone ? &*group->bone : nullptr;
}

namespace {
// Moves and turns a Bone's local transform about its base.
void offset_pose(TransformIntent& transform, Point move, double degrees) {
  transform.position.x += move.x;
  transform.position.y += move.y;
  transform.rotation += degrees;
  if (!transform.affine) return;
  const double radians = degrees * std::numbers::pi / 180;
  const double c = std::cos(radians), s = std::sin(radians);
  auto& m = *transform.affine;
  m = {c * m[0] - s * m[1], s * m[0] + c * m[1], c * m[2] - s * m[3], s * m[2] + c * m[3], m[4] + move.x, m[5] + move.y};
}

// A bound Bone's base and a point one unit along it, as its first binding captured
// them, on the canvas.
struct BoundFrame final {
  Point base, along;
};
std::unordered_map<Uuid, BoundFrame> bound_frames(const Document& doc) {
  std::unordered_map<Uuid, BoundFrame> frames;
  for (const auto& bend : doc.bends()) {
    if (bend.kind != DeformerKind::rig_binding) continue;
    const auto world = doc.world_matrix(bend.id);
    if (!world) continue;
    for (const auto& bone : bend.rig_binding.route) {
      const Point along{bone.origin.x + std::cos(bone.angle), bone.origin.y + std::sin(bone.angle)};
      frames.try_emplace(bone.bone, BoundFrame{transform_point(*world, bone.origin), transform_point(*world, along)});
    }
  }
  return frames;
}
}  // namespace

bool hold_bone_poses(Document& doc) {
  const auto frames = bound_frames(doc);
  // Parents first: a child is placed inside its parent's bound pose.
  std::vector<std::pair<std::size_t, Uuid>> ordered;
  for (const auto& group : doc.groups()) {
    if (!group.bone || !frames.contains(group.id)) continue;
    std::size_t depth = 0;
    for (auto node = doc.parent_of(group.id); node; node = doc.parent_of(*node)) ++depth;
    ordered.emplace_back(depth, group.id);
  }
  std::ranges::stable_sort(ordered, {}, &std::pair<std::size_t, Uuid>::first);
  bool any = false;
  for (const auto& [depth, id] : ordered) {
    const auto* group = doc.find_group(id);
    const auto world = doc.world_matrix(id);
    if (!group || !world || group->transform.animation_space || !group->transform.prefixes.empty()) continue;
    const auto from_local = inverse(affine_from(group->transform));
    if (!from_local) continue;
    const auto parent = compose(*world, *from_local);
    const auto to_parent = inverse(parent);
    if (!to_parent) continue;
    const auto& frame = frames.at(id);
    const Point base = transform_point(*world, {0, 0}), tip = transform_point(*world, {1, 0});
    const Point now{tip.x - base.x, tip.y - base.y}, bound{frame.along.x - frame.base.x, frame.along.y - frame.base.y};
    double turn = std::atan2(now.x * bound.y - now.y * bound.x, now.x * bound.x + now.y * bound.y);
    // A mirrored parent turns its children the other way.
    if (parent.a * parent.d - parent.b * parent.c < 0) turn = -turn;
    const Point from = transform_point(*to_parent, base), to = transform_point(*to_parent, frame.base);
    const Point move{to.x - from.x, to.y - from.y};
    // Already in its bound pose, as far as the captured numbers tell.
    if (std::hypot(move.x, move.y) < 1e-6 && std::abs(turn) < 1e-8) continue;
    const double degrees = turn * 180 / std::numbers::pi;
    auto value = *group;
    offset_pose(value.transform, move, degrees);
    value.bone->held_pose.position.x -= move.x;
    value.bone->held_pose.position.y -= move.y;
    value.bone->held_pose.rotation -= degrees;
    any |= doc.replace_group(id, std::move(value));
  }
  return any;
}

bool release_bone_poses(Document& doc) {
  std::vector<GroupIntent> posed;
  for (const auto& group : doc.groups()) {
    if (!group.bone || group.bone->held_pose == BoneRest{}) continue;
    auto value = group;
    offset_pose(value.transform, value.bone->held_pose.position, value.bone->held_pose.rotation);
    value.bone->held_pose = {};
    posed.push_back(std::move(value));
  }
  bool any = false;
  for (auto& value : posed) {
    const auto id = value.id;
    any |= doc.replace_group(id, std::move(value));
  }
  return any;
}

std::optional<AnimationValue> bone_property_value(const Document& doc, const Uuid& id,
                                                  std::string_view property) noexcept {
  const auto* bone = bone_of(doc, id);
  if (!bone) return {};
  if (const auto* spec = bone_number(property)) return bone->*spec->member;
  if (const auto* spec = bone_boolean(property)) return bone->*spec->member;
  return {};
}

bool set_bone_property(Document& doc, const Uuid& id, std::string_view property,
                       const AnimationValue& value, bool sampled) noexcept {
  auto* bone = mutable_bone_of(doc, id);
  if (!bone || !bone_property_value(doc, id, property)) return false;
  auto candidate = *bone;
  const auto number = [&](double& target, double minimum, double maximum) {
    const auto* v = std::get_if<double>(&value);
    if (!v || !std::isfinite(*v) || *v < minimum || *v > maximum) return false;
    target = *v;
    return true;
  };
  const auto boolean = [&](bool& target) {
    const auto* v = std::get_if<bool>(&value);
    if (!v) return false;
    target = *v;
    return true;
  };
  bool ok = false;
  if (const auto* spec = bone_number(property)) ok = number(candidate.*spec->member, spec->minimum, spec->maximum);
  else if (const auto* flag = bone_boolean(property)) ok = boolean(candidate.*flag->member);
  // Sampled limits may cross transiently; the solver orders them.
  if (!ok || (!sampled && !valid_bone(candidate))) return false;
  *bone = candidate;
  return true;
}

std::optional<double> bone_length_value(const Document& doc, const Uuid& id) noexcept {
  const auto* bone = bone_of(doc, id);
  return bone ? std::optional{bone->length} : std::nullopt;
}
bool set_bone_length(Document& doc, const Uuid& id, double value) noexcept {
  auto* bone = mutable_bone_of(doc, id);
  if (!bone || !std::isfinite(value) || value <= 0 || value > kMaximumBoneLength) return false;
  bone->length = value;
  return true;
}

std::vector<Uuid> rig_chain_bones(const Document& doc, const Uuid& root, const Uuid& end) {
  if (root == end || !bone_of(doc, root) || !bone_of(doc, end)) return {};
  std::vector<Uuid> bones{end};
  for (auto node = doc.parent_of(end); node; node = doc.parent_of(*node)) {
    if (*node == root) {
      bones.push_back(root);
      std::ranges::reverse(bones);
      return bones;
    }
    const auto* group = doc.find_group(*node);
    if (!group) return {};
    if (group->bone) {
      if (bones.size() + 1 >= kMaximumIkChainBones) return {};
      bones.push_back(*node);
    }
  }
  return {};
}

std::vector<Uuid> constraint_chain_bones(const Document& doc, const Uuid& root, const ConstraintTag& tag) {
  if (tag.kind == ObjectConstraintKind::spring_chain && tag.ik.end_bone.empty())
    return bone_of(doc, root) ? std::vector{root} : std::vector<Uuid>{};
  return constraint_kind_is_chain(tag.kind) ? rig_chain_bones(doc, root, tag.ik.end_bone) : std::vector<Uuid>{};
}

std::optional<std::pair<Uuid, Uuid>> rig_chain_pair(const Document& doc, const Uuid& a, const Uuid& b) {
  if (!rig_chain_bones(doc, a, b).empty()) return std::pair{a, b};
  if (!rig_chain_bones(doc, b, a).empty()) return std::pair{b, a};
  return std::nullopt;
}

std::string rig_chain_route_problem(const Document& doc, const Uuid& root, const IkChainSettings& ik) {
  if (!bone_of(doc, root)) return "IK Chain tags belong on a Bone";
  if (ik.end_bone.text().empty() || rig_chain_bones(doc, root, ik.end_bone).empty())
    return "The end Bone must be a descendant Bone of the root, linked through Bones (ordinary Groups may sit "
           "between them), at most 64 Bones";
  const auto inside = [&](const Uuid& id) {
    for (auto node = std::optional{id}; node; node = doc.parent_of(*node))
      if (*node == root) return true;
    return false;
  };
  const auto target = [&](const Uuid& id, std::string_view role) -> std::string {
    if (!doc.contains_node(id) || !doc.transform_of(id)) return std::string(role) + " is missing";
    if (inside(id)) return std::string(role) + " cannot be inside the chain it drives";
    if (doc.owning_artboard(id) != doc.owning_artboard(root)) return std::string(role) + " is on another artboard";
    return {};
  };
  if (ik.end_target.text().empty()) return "Pick an End Target";
  if (auto problem = target(ik.end_target, "End Target"); !problem.empty()) return problem;
  if (!ik.bend_target.text().empty())
    if (auto problem = target(ik.bend_target, "Bend Target"); !problem.empty()) return problem;
  return {};
}

std::string rig_chain_problem(const Document& doc, const Uuid& root, const Uuid& tag_id, const IkChainSettings& ik) {
  if (auto problem = rig_chain_route_problem(doc, root, ik); !problem.empty()) return problem;
  // Competing ownership: another chain owning any Bone of this one.
  const auto bones = rig_chain_bones(doc, root, ik.end_bone);
  for (const auto& stack : doc.object_constraints.all())
    for (const auto& tag : stack.tags) {
      if (!constraint_kind_is_chain(tag.kind) || tag.id == tag_id) continue;
      if (stack.owner == root) return "This Bone already owns a chain";
      for (const auto& other : constraint_chain_bones(doc, stack.owner, tag))
        if (std::ranges::find(bones, other) != bones.end()) return "Another chain already owns these bones";
    }
  return {};
}
std::optional<double> ik_end_offset(const Document& document, const Uuid& end_bone, const Uuid& target) {
  const auto* end = document.find_group(end_bone);
  const auto target_world = document.world_matrix(target);
  if (!end || !target_world) return std::nullopt;
  for (const auto& child : end->children) {
    const auto* group = document.find_group(child);
    if (!group || !group->bone) continue;
    const auto world = document.world_matrix(child);
    if (!world) return std::nullopt;
    const double degrees = 180.0 / std::numbers::pi;
    return std::remainder(std::atan2(world->b, world->a) * degrees - std::atan2(target_world->b, target_world->a) * degrees, 360.0);
  }
  return std::nullopt;
}

}  // namespace vecto::core
