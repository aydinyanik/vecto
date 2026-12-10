#include "vecto/core/rig_poses.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/custom_property.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/path_point_animation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {

std::string address_key(const Uuid& owner, std::string_view property) {
  return owner.text() + '\n' + std::string(property);
}

}  // namespace

std::string rig_pose_weight_address(const Uuid& tag, const Uuid& pose) {
  return std::string(kConstraintTagPrefix) + tag.text() + ".pose." + pose.text() + "." + std::string(kRigPoseWeight);
}

RigPoseBlend rig_pose_blend(std::string_view property) noexcept {
  if (property == kTransformScaleX || property == kTransformScaleY || property == "bone.stretch")
    return RigPoseBlend::multiply;
  if (property == kNodeVisibility || property == kDrawingShow || property.starts_with("custom.boolean.") ||
      property.starts_with("custom.choice."))
    return RigPoseBlend::step;
  return RigPoseBlend::add;
}

std::vector<std::string> rig_pose_properties(const Document& document, const Uuid& object, bool path_points) {
  std::vector<std::string> result;
  const auto add = [&](std::string_view address) {
    if (animatable_property_type(document, object, address)) result.emplace_back(address);
  };
  if (document.transform_of(object))
    for (const auto property : {kTransformPositionX, kTransformPositionY, kTransformRotation, kTransformScaleX,
                                kTransformScaleY})
      add(property);
  const auto* group = document.find_group(object);
  if (group && group->bone) add("bone.stretch");
  add(kNodeOpacity);
  add(kNodeVisibility);
  if (group && group->drawing_sheet) add(kDrawingShow);
  if (const auto* custom = document.custom_properties.of(object))
    for (const auto& property : custom->properties) add(custom_property_address(property));
  if (const auto* path = path_points ? document.find_path(object) : nullptr)
    for (const auto& contour : path->contours)
      for (const auto& anchor : contour.anchors)
        for (const auto field : {"position.x", "position.y", "incoming.x", "incoming.y", "outgoing.x", "outgoing.y"})
          add(path_point_animation_property(anchor.id, field));
  return result;
}

std::size_t rig_pose_path_anchors(const Document& document, const Uuid& root) {
  std::size_t anchors = 0;
  for (const auto& object : rig_pose_scope(document, root))
    if (const auto* path = document.find_path(object))
      for (const auto& contour : path->contours) anchors += contour.anchors.size();
  return anchors;
}

std::vector<Uuid> rig_pose_scope(const Document& document, const Uuid& root) {
  std::vector<Uuid> result;
  if (!document.contains_node(root)) return result;
  std::vector<Uuid> pending{root};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    result.push_back(id);
    if (const auto* children = document.children_of(id))
      for (auto child = children->rbegin(); child != children->rend(); ++child) pending.push_back(*child);
  }
  return result;
}

std::vector<RigPoseValue> rig_pose_values(const Document& document, const Uuid& root) {
  std::vector<RigPoseValue> result;
  const bool path_points = rig_pose_path_anchors(document, root) <= kRigPosePathAnchors;
  for (const auto& object : rig_pose_scope(document, root))
    for (auto& property : rig_pose_properties(document, object, path_points))
      if (auto value = animation_base_value(document, object, property))
        result.push_back({object, std::move(property), std::move(*value)});
  return result;
}

bool rig_pose_value_differs(const AnimationValue& a, const AnimationValue& b) noexcept {
  if (const auto* x = std::get_if<double>(&a))
    if (const auto* y = std::get_if<double>(&b)) return std::abs(*x - *y) > 1e-7 * std::max({1.0, std::abs(*x), std::abs(*y)});
  if (const auto* x = std::get_if<Color>(&a))
    if (const auto* y = std::get_if<Color>(&b))
      return x->space != y->space || std::abs(x->red - y->red) > 1e-6 || std::abs(x->green - y->green) > 1e-6 ||
             std::abs(x->blue - y->blue) > 1e-6 || std::abs(x->alpha - y->alpha) > 1e-6;
  return a != b;
}

bool valid_rig_pose_set(const Document& document, const Uuid&, const RigPoseSet& set) {
  // Structure only: a value whose object left the hierarchy or whose property was removed
  // stays harmless (the blend skips it), so documents never fail to load over it.
  if (set.neutral.size() > kMaximumRigPoseValues || set.poses.size() > kMaximumRigPoses) return false;
  const auto valid = [&](const RigPoseValue& value) {
    const auto* number = std::get_if<double>(&value.value);
    return document.contains_node(value.owner) && !value.property.empty() && (!number || std::isfinite(*number));
  };
  std::unordered_map<std::string, std::size_t> neutral;  // address -> value type
  for (const auto& value : set.neutral)
    if (!valid(value) || !neutral.emplace(address_key(value.owner, value.property), value.value.index()).second) return false;
  std::size_t total{};
  for (const auto& pose : set.poses) {
    std::unordered_set<std::string> seen;
    total += pose.values.size();
    for (const auto& value : pose.values) {
      const auto key = address_key(value.owner, value.property);
      const auto found = neutral.find(key);
      if (found == neutral.end() || found->second != value.value.index() || !seen.insert(key).second || !valid(value))
        return false;
    }
  }
  return total <= kMaximumRigPoseValues;
}

void erase_rig_pose_references(RigPoseSet& set, const std::function<bool(const Uuid&)>& erased) {
  const auto gone = [&](const RigPoseValue& value) { return erased(value.owner); };
  std::erase_if(set.neutral, gone);
  for (auto& pose : set.poses) std::erase_if(pose.values, gone);
}

std::vector<RigPoseChange> rig_pose_changes(const RigPoseSet& set, const RigPose& pose) {
  std::vector<RigPoseChange> result;
  for (const auto& value : pose.values) {
    const auto neutral = std::ranges::find_if(set.neutral, [&](const RigPoseValue& entry) {
      return entry.owner == value.owner && entry.property == value.property;
    });
    if (neutral == set.neutral.end()) continue;
    const auto blend = rig_pose_blend(value.property);
    AnimationValue change = value.value;
    bool additive = false;
    if (value.value.index() != neutral->value.index()) continue;
    if (const auto* p = std::get_if<double>(&value.value); p && blend != RigPoseBlend::step) {
      const double n = std::get<double>(neutral->value);
      // A sign flip or a zero Neutral has no factor: it adds the difference instead.
      const bool multiplied = blend == RigPoseBlend::multiply;
      additive = multiplied && (std::abs(n) <= 1e-12 || *p / n <= 0);
      change = multiplied && !additive ? *p / n : *p - n;
    } else if (const auto* integer = std::get_if<std::int64_t>(&value.value); integer && blend != RigPoseBlend::step) {
      const auto n = std::get<std::int64_t>(neutral->value);
      if ((n > 0 && *integer < (std::numeric_limits<std::int64_t>::min)() + n) ||
          (n < 0 && *integer > (std::numeric_limits<std::int64_t>::max)() + n)) continue;
      change = *integer - n;
    } else if (const auto* rgba = std::get_if<Color>(&value.value)) {
      const auto& n = std::get<Color>(neutral->value);
      auto delta = *rgba;
      delta.red -= n.red;
      delta.green -= n.green;
      delta.blue -= n.blue;
      delta.alpha -= n.alpha;
      change = delta;
    }
    result.push_back({value.owner, value.property, std::move(change), additive});
  }
  return result;
}

std::optional<AnimationValue> apply_rig_pose_change(std::string_view property, const AnimationValue& base,
                                                    const AnimationValue& change, double amount, bool additive) {
  const auto blend = rig_pose_blend(property);
  if (blend == RigPoseBlend::step || std::holds_alternative<bool>(base) || std::holds_alternative<std::string>(base))
    return amount >= 0.5 && base.index() == change.index() ? std::optional{change} : std::nullopt;
  if (const auto* d = std::get_if<double>(&base)) {
    const auto* c = std::get_if<double>(&change);
    if (!c) return std::nullopt;
    return blend == RigPoseBlend::multiply && !additive ? *d * std::pow(*c, amount) : *d + amount * *c;
  }
  if (const auto* d = std::get_if<std::int64_t>(&base)) {
    const auto* c = std::get_if<std::int64_t>(&change);
    if (!c) return std::nullopt;
    const double rounded = std::round(double(*d) + amount * double(*c));
    if (!std::isfinite(rounded) || rounded < -0x1p63 || rounded >= 0x1p63)
      return std::nullopt;
    return static_cast<std::int64_t>(rounded);
  }
  if (const auto* d = std::get_if<Color>(&base)) {
    const auto* c = std::get_if<Color>(&change);
    if (!c) return std::nullopt;
    auto result = *d;
    result.red += amount * c->red;
    result.green += amount * c->green;
    result.blue += amount * c->blue;
    result.alpha = std::clamp(result.alpha + amount * c->alpha, 0.0, 1.0);
    return result;
  }
  return std::nullopt;
}

bool isolate_rig_pose(Document& document, const Uuid& tag, const Uuid& pose) {
  const auto owner = document.object_constraints.owner_of_tag(tag);
  if (!owner) return false;
  auto tags = document.object_constraints.find(*owner)->tags;
  auto& entry = *std::ranges::find(tags, tag, &ConstraintTag::id);
  if (entry.kind != ObjectConstraintKind::poses) return false;
  const auto kept = std::ranges::find(entry.poses.poses, pose, &RigPose::id);
  if (kept == entry.poses.poses.end()) return false;
  auto only = *kept;
  only.weight = 1;
  entry.poses.poses = {std::move(only)};
  entry.enabled = true;
  entry.strength = 1;
  const auto prefix = constraint_tag_address(tag, "");
  std::erase_if(document.mutable_animation_tracks(), [&](const AnimationTrack& track) {
    return track.owner == *owner && track.property.starts_with(prefix);
  });
  return document.object_constraints.set(*owner, std::move(tags));
}

}  // namespace vecto::core
