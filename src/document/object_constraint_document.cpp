#include "vecto/core/object_constraint.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {
constexpr std::string_view kTargetSegment = ".target.";

bool finite(Point p) noexcept { return std::isfinite(p.x) && std::isfinite(p.y); }

// True when `node` is `ancestor` or lies below it.
bool inside(const Document& document, const Uuid& node, const Uuid& ancestor) {
  std::size_t depth{};
  for (auto cursor = std::optional{node}; cursor && depth < 4096; cursor = document.parent_of(*cursor), ++depth)
    if (*cursor == ancestor) return true;
  return false;
}
}  // namespace

namespace {
struct KindName final {
  ObjectConstraintKind kind;
  std::string_view name, label;
};
constexpr std::array kKindNames{
    KindName{ObjectConstraintKind::transform, "transform", "Transform"},
    KindName{ObjectConstraintKind::parent, "parent", "Parent"},
    KindName{ObjectConstraintKind::ik_chain, "ik_chain", "IK Chain"},
    KindName{ObjectConstraintKind::aim, "aim", "Aim"},
    KindName{ObjectConstraintKind::limit, "limit", "Limit"},
    KindName{ObjectConstraintKind::distance, "distance", "Distance"},
    KindName{ObjectConstraintKind::path_follow, "path_follow", "Path Follow"},
    KindName{ObjectConstraintKind::attach, "attach", "Attach"},
    KindName{ObjectConstraintKind::spring, "spring", "Spring"},
    KindName{ObjectConstraintKind::delay, "delay", "Delay"},
    KindName{ObjectConstraintKind::spring_chain, "spring_chain", "Spring Chain"},
    KindName{ObjectConstraintKind::poses, "poses", "Poses"},
    KindName{ObjectConstraintKind::track, "track", "Track"},
    KindName{ObjectConstraintKind::stabilize, "stabilize", "Stabilize"},
    KindName{ObjectConstraintKind::landmark, "landmark", "Landmark"},
};
static_assert(kKindNames.size() == kObjectConstraintKinds.size());
const KindName& kind_entry(ObjectConstraintKind kind) noexcept {
  for (const auto& entry : kKindNames) if (entry.kind == kind) return entry;
  return kKindNames.front();
}
}  // namespace

std::string_view object_constraint_kind_name(ObjectConstraintKind kind) noexcept { return kind_entry(kind).name; }
std::string_view object_constraint_kind_label(ObjectConstraintKind kind) noexcept { return kind_entry(kind).label; }
std::optional<ObjectConstraintKind> parse_object_constraint_kind(std::string_view name) noexcept {
  for (const auto& entry : kKindNames) if (entry.name == name) return entry.kind;
  return std::nullopt;
}

ConstraintChannels constraint_written_channels(const ConstraintTag& tag) noexcept {
  auto channels = tag.channels;
  switch (tag.kind) {
    case ObjectConstraintKind::aim: return {false, false, true, false, false};
    case ObjectConstraintKind::distance: return {true, true, false, false, false};
    case ObjectConstraintKind::path_follow:
    case ObjectConstraintKind::attach:
      channels.rotation = channels.rotation && tag.settings.align;
      channels.scale_x = channels.scale_x && tag.kind == ObjectConstraintKind::attach && tag.settings.follow_stretch;
      channels.scale_y = channels.scale_y && tag.kind == ObjectConstraintKind::attach && tag.settings.follow_stretch;
      return channels;
    case ObjectConstraintKind::ik_chain:
    case ObjectConstraintKind::spring_chain:
    case ObjectConstraintKind::poses: return {false, false, false, false, false};
    // Landmark writes the owner's 3-D position (X, Y and Z together; no channel mask).
    case ObjectConstraintKind::landmark: return {true, true, false, false, false};
    default: return channels;
  }
}

ConstraintChannels constraint_default_channels(ObjectConstraintKind kind) noexcept {
  switch (kind) {
    case ObjectConstraintKind::limit: return {true, true, false, false, false};
    case ObjectConstraintKind::spring:
    case ObjectConstraintKind::delay: return {true, true, true, false, false};
    case ObjectConstraintKind::track:
    case ObjectConstraintKind::stabilize:
    case ObjectConstraintKind::landmark: return {true, true, false, false, false};
    default: return {};
  }
}

std::string_view object_constraint_space_name(ObjectConstraintSpace space) noexcept {
  return space == ObjectConstraintSpace::local ? "local" : "world";
}
std::optional<ObjectConstraintSpace> parse_object_constraint_space(std::string_view name) noexcept {
  if (name == "world") return ObjectConstraintSpace::world;
  if (name == "local") return ObjectConstraintSpace::local;
  return std::nullopt;
}

bool valid_constraint_tag(const ConstraintTag& tag) noexcept {
  if (tag.id.empty() || !std::isfinite(tag.strength) || tag.strength < 0 || tag.strength > 1 ||
      tag.targets.size() > 64)
    return false;
  if (tag.kind == ObjectConstraintKind::ik_chain) return tag.targets.empty() && valid_ik_chain(tag.ik);
  if (tag.kind == ObjectConstraintKind::spring_chain) {
    // Only the end Bone of the IK settings applies.
    IkChainSettings plain;
    plain.end_bone = tag.ik.end_bone;
    if (tag.ik != plain) return false;
  }
  if (!valid_constraint_settings(tag.settings) || (!constraint_kind_has_targets(tag.kind) && !tag.targets.empty()))
    return false;
  // Poses keep their values in `poses` (checked against the document by set); the
  // other kinds carry none, and a Poses tag has no IK settings.
  if (tag.kind != ObjectConstraintKind::poses) {
    if (tag.poses != RigPoseSet{}) return false;
  } else if (tag.ik != IkChainSettings{} || tag.poses.poses.size() > kMaximumRigPoses) {
    return false;
  }
  for (const auto& pose : tag.poses.poses)
    if (pose.id.empty() || pose.name.empty() || pose.name.size() > 256 || !std::isfinite(pose.weight) ||
        pose.weight < 0 || pose.weight > 1)
      return false;
  for (const auto& target : tag.targets)
    if (target.id.empty() || !std::isfinite(target.weight) || target.weight < 0 || target.weight > kConstraintMaxWeight ||
        !finite(target.offset_position) || !std::isfinite(target.offset_rotation) || !finite(target.offset_scale) ||
        (target.track && (!constraint_kind_follows_tracks(tag.kind) || target.track->track.empty() ||
                          target.object.empty() || !finite(target.track->reference) ||
                          (target.track->corners && !std::ranges::all_of(*target.track->corners, [](Point p) { return finite(p); })))))
      return false;
  return true;
}

bool valid_constraint_owner(const Document& document, const Uuid& owner) noexcept {
  return document.contains_node(owner) && document.transform_of(owner) && !document.find_artboard(owner);
}

std::optional<Uuid> constraint_generator_owner(const Document& document, const Uuid& owner) {
  std::size_t depth{};
  for (auto parent = document.parent_of(owner); parent && depth < 4096; parent = document.parent_of(*parent), ++depth)
    if (const auto* generator = document.find_generate_modifier(*parent)) switch (generator->kind) {
        case GenerateModifierKind::cloner:
        case GenerateModifierKind::automata:
        case GenerateModifierKind::packing:
        case GenerateModifierKind::circle_packing:
        case GenerateModifierKind::particle_system: return *parent;
        default: break;
      }
  return std::nullopt;
}

bool constraint_tag_property(std::string_view property) noexcept { return property.starts_with(kConstraintTagPrefix); }

std::string constraint_tag_address(const Uuid& tag, std::string_view member) {
  return std::string(kConstraintTagPrefix) + tag.text() + "." + std::string(member);
}
std::string constraint_target_address(const Uuid& tag, const Uuid& target, std::string_view member) {
  return std::string(kConstraintTagPrefix) + tag.text() + std::string(kTargetSegment) + target.text() + "." +
         std::string(member);
}
std::optional<Uuid> constraint_tag_of_address(std::string_view property) {
  if (!constraint_tag_property(property)) return std::nullopt;
  property.remove_prefix(kConstraintTagPrefix.size());
  const auto id = property.substr(0, property.find('.'));
  if (!is_uuid_v7(id)) return std::nullopt;
  return Uuid{id};
}

std::vector<std::string> constraint_tag_addresses(const ConstraintTag& tag) {
  std::vector<std::string> result;
  for (const auto member : {kConstraintEnabled, kConstraintStrength})
    result.push_back(constraint_tag_address(tag.id, member));
  if (tag.kind == ObjectConstraintKind::ik_chain) {
    for (const auto& spec : kIkChainNumbers) result.push_back(constraint_tag_address(tag.id, spec.id));
    for (const auto& spec : kIkChainBooleans) result.push_back(constraint_tag_address(tag.id, spec.id));
    return result;
  }
  if (tag.kind == ObjectConstraintKind::poses) {
    for (const auto& pose : tag.poses.poses) result.push_back(rig_pose_weight_address(tag.id, pose.id));
    return result;
  }
  // A Spring Chain writes its Bones' rotation and stretch: no channel mask.
  if (tag.kind == ObjectConstraintKind::spring_chain)
    result.push_back(constraint_tag_address(tag.id, kConstraintSpace));
  else
    for (const auto member : {kConstraintSpace, kConstraintPositionX, kConstraintPositionY, kConstraintRotation,
                              kConstraintScaleX, kConstraintScaleY})
      result.push_back(constraint_tag_address(tag.id, member));
  const auto bit = constraint_kind_bit(tag.kind);
  for (const auto& spec : kConstraintTagNumbers)
    if (spec.kind == tag.kind) result.push_back(constraint_tag_address(tag.id, spec.id));
  for (const auto& spec : kConstraintTagBooleans)
    if (spec.kinds & bit) result.push_back(constraint_tag_address(tag.id, spec.id));
  if (kConstraintAxisKinds & bit) result.push_back(constraint_tag_address(tag.id, kConstraintAxis));
  if (tag.kind == ObjectConstraintKind::distance) result.push_back(constraint_tag_address(tag.id, kConstraintDistanceMode));
  if (tag.kind == ObjectConstraintKind::stabilize)
    for (const auto member : {kStabilizeReferenceFrame, kStabilizeSmoothing, kStabilizePositionMode, kStabilizeRotationMode})
      result.push_back(constraint_tag_address(tag.id, member));
  for (const auto& target : tag.targets)
    for (const auto member : {kConstraintWeight, kConstraintOffsetX, kConstraintOffsetY, kConstraintOffsetRotation,
                              kConstraintOffsetScaleX, kConstraintOffsetScaleY})
      result.push_back(constraint_target_address(tag.id, target.id, member));
  return result;
}

ConstraintPose constraint_pose(const AffineTransform& m, Point pivot) noexcept {
  const double sx = std::hypot(m.a, m.b);
  const double det = m.a * m.d - m.b * m.c;
  return {transform_point(m, pivot), std::atan2(m.b, m.a) * 180.0 / std::numbers::pi, {sx, sx > 1e-12 ? det / sx : 0.0}};
}

void set_parent_offset(ConstraintTarget& target, const AffineTransform& relative) noexcept {
  const auto pose = constraint_pose(relative, {});
  target.offset_position = pose.position;
  target.offset_rotation = pose.rotation;
  target.offset_scale = pose.scale;
}

AffineTransform constraint_offset_matrix(const ConstraintTarget& target) noexcept {
  TransformIntent offset;
  offset.position = target.offset_position;
  offset.rotation = target.offset_rotation;
  offset.scale = target.offset_scale;
  return affine_from(offset);
}

void renew_constraint_identities(std::vector<ConstraintTag>& tags, std::vector<std::pair<std::string, Uuid>>& renamed) {
  for (auto& tag : tags) {
    renamed.emplace_back(tag.id.text(), make_uuid_v7());
    tag.id = renamed.back().second;
    for (auto& target : tag.targets) {
      renamed.emplace_back(target.id.text(), make_uuid_v7());
      target.id = renamed.back().second;
    }
    for (auto& pose : tag.poses.poses) {
      renamed.emplace_back(pose.id.text(), make_uuid_v7());
      pose.id = renamed.back().second;
    }
  }
}

const std::vector<ObjectConstraints>& ObjectConstraintFamily::all() const noexcept { return doc().object_constraints_; }

const ObjectConstraints* ObjectConstraintFamily::find(const Uuid& owner) const noexcept {
  const auto& stacks = doc().object_constraints_;
  const auto found = std::ranges::find(stacks, owner, &ObjectConstraints::owner);
  return found == stacks.end() ? nullptr : &*found;
}

const ConstraintTag* ObjectConstraintFamily::tag(const Uuid& tag) const noexcept {
  for (const auto& stack : doc().object_constraints_)
    for (const auto& value : stack.tags)
      if (value.id == tag) return &value;
  return nullptr;
}

std::optional<Uuid> ObjectConstraintFamily::owner_of_tag(const Uuid& tag) const noexcept {
  for (const auto& stack : doc().object_constraints_)
    if (std::ranges::find(stack.tags, tag, &ConstraintTag::id) != stack.tags.end()) return stack.owner;
  return std::nullopt;
}

ConstraintTag* ObjectConstraintFamily::mutable_tag(const Uuid& tag) {
  const auto owner = owner_of_tag(tag);
  if (!owner) return nullptr;
  const auto& stacks = std::as_const(doc().object_constraints_).values();
  const auto index = static_cast<std::size_t>(std::ranges::find(stacks, *owner, &ObjectConstraints::owner) - stacks.begin());
  auto& tags = doc().object_constraints_[index].tags;
  return &*std::ranges::find(tags, tag, &ConstraintTag::id);
}

bool ObjectConstraintFamily::set(const Uuid& owner, std::vector<ConstraintTag> tags) {
  auto& document = doc();
  if (!valid_constraint_owner(document, owner) || document.effective_lock(owner, LockScope::full_branch) ||
      document.effective_lock(owner, LockScope::transform))
    return false;
  std::unordered_set<Uuid> ids;
  const auto* board = document.owning_artboard(owner);
  for (const auto& tag : tags) {
    if (!valid_constraint_tag(tag) || !ids.insert(tag.id).second || document.contains_node(tag.id)) return false;
    if (tag.kind == ObjectConstraintKind::spring_chain) {
      // The chain lives below its root Bone (an empty end Bone: the root alone).
      if (!document.find_group(owner) || !document.find_group(owner)->bone) return false;
      if (!tag.ik.end_bone.empty() && (tag.ik.end_bone == owner || !inside(document, tag.ik.end_bone, owner)))
        return false;
    }
    if (tag.kind == ObjectConstraintKind::ik_chain) {
      // The chain lives below its root Bone; its targets lie outside it.
      if (!document.find_group(owner) || !document.find_group(owner)->bone) return false;
      if (!tag.ik.end_bone.empty() && (tag.ik.end_bone == owner || !inside(document, tag.ik.end_bone, owner)))
        return false;
      for (const auto* object : {&tag.ik.end_target, &tag.ik.bend_target})
        if (!object->empty() && (!valid_constraint_owner(document, *object) || inside(document, *object, owner) ||
                                 document.owning_artboard(*object) != board))
          return false;
    }
    if (tag.kind == ObjectConstraintKind::poses) {
      for (const auto& pose : tag.poses.poses)
        if (!ids.insert(pose.id).second) return false;
      if (!valid_rig_pose_set(document, owner, tag.poses)) return false;
    }
    for (const auto& target : tag.targets) {
      if (!ids.insert(target.id).second) return false;
      // A stale selection (its tag deleted) stays; the pass diagnoses it.
      if (!target.selection.empty() && tag.kind != ObjectConstraintKind::attach) return false;
      if (target.pin && (tag.kind != ObjectConstraintKind::attach || !target.selection.empty() || target.object.empty() ||
                         (target.pin->part != target.object && !inside(document, target.pin->part, target.object))))
        return false;
      if (target.object.empty()) continue;
      // Stabilize moves its owner (footage) by the tracks of a Motion Tracker inside it.
      if (tag.kind == ObjectConstraintKind::stabilize) {
        if (!document.motion_tracking.find(target.object) || document.motion_tracking.footage(target.object) != owner)
          return false;
        continue;
      }
      // Track and Landmark follow a Motion Tracker's tracks; a tracker's own transform is fixed.
      if ((tag.kind == ObjectConstraintKind::track || tag.kind == ObjectConstraintKind::landmark) &&
          (!document.motion_tracking.find(target.object) || document.motion_tracking.find(owner)))
        return false;
      if (!valid_constraint_owner(document, target.object) || inside(document, target.object, owner) ||
          document.owning_artboard(target.object) != board)
        return false;
    }
  }
  // Tag identities are unique across every owner.
  for (const auto& stack : std::as_const(document.object_constraints_))
    if (stack.owner != owner)
      for (const auto& tag : stack.tags)
        if (ids.contains(tag.id)) return false;
  const auto& current = std::as_const(document.object_constraints_).values();
  const auto found = std::ranges::find(current, owner, &ObjectConstraints::owner);
  if (found == current.end() && tags.empty()) return true;
  if (found != current.end() && found->tags == tags) return true;
  const bool structural = found == current.end() || found->tags.size() != tags.size() ||
      !std::ranges::equal(found->tags, tags, [](const auto& a, const auto& b) { return a.id == b.id; });
  if (tags.empty())
    document.object_constraints_.erase_if([&](const auto& stack) { return stack.owner == owner; });
  else if (found == current.end())
    document.object_constraints_.push_back({owner, std::move(tags), {}});
  else
    document.object_constraints_[static_cast<std::size_t>(found - current.begin())].tags = std::move(tags);
  std::erase_if(document.mutable_animation_tracks(), [&](const auto& track) {
    return track.owner == owner && constraint_tag_property(track.property) &&
           !animatable_property_type(document, owner, track.property);
  });
  document.mark_changed({owner}, structural);
  return true;
}

const std::vector<FieldAssignment>* ObjectConstraintFamily::fields(const Uuid& owner) const noexcept {
  const auto* stack = find(owner);
  return stack ? &stack->fields : nullptr;
}

std::vector<FieldAssignment>* ObjectConstraintFamily::mutable_fields(const Uuid& owner) {
  const auto& stacks = std::as_const(doc().object_constraints_).values();
  const auto found = std::ranges::find(stacks, owner, &ObjectConstraints::owner);
  if (found == stacks.end()) return nullptr;
  return &doc().object_constraints_[static_cast<std::size_t>(found - stacks.begin())].fields;
}

bool ObjectConstraintFamily::set_fields(const Uuid& owner, std::vector<FieldAssignment> fields) {
  if (!find(owner) || !valid_field_layers(fields) || doc().effective_lock(owner, LockScope::full_branch)) return false;
  *mutable_fields(owner) = std::move(fields);
  doc().mark_changed({owner}, false);
  return true;
}

bool ObjectConstraintFamily::commit_values(const Uuid& owner) {
  const auto* stack = find(owner);
  if (!stack || !std::ranges::all_of(stack->tags, valid_constraint_tag)) return false;
  doc().mark_changed({owner}, false);
  return true;
}

void ObjectConstraintFamily::erase_references(const std::function<bool(const Uuid&)>& erased) {
  auto& stacks = doc().object_constraints_;
  stacks.erase_if([&](const auto& stack) { return erased(stack.owner); });
  const auto erased_source = [&](const FieldAssignment& layer) {
    return layer.kind == FieldLayerKind::source && erased(layer.field_id);
  };
  const auto affected = [&](const ObjectConstraints& stack) {
    return std::ranges::any_of(stack.fields, erased_source) || std::ranges::any_of(stack.tags, [&](const auto& tag) {
      return std::ranges::any_of(tag.targets, [&](const auto& target) {
               return (!target.object.empty() && erased(target.object)) || (target.pin && erased(target.pin->part));
             }) ||
             std::ranges::any_of(std::array{&tag.ik.end_bone, &tag.ik.end_target, &tag.ik.bend_target},
                                 [&](const Uuid* object) { return !object->empty() && erased(*object); }) ||
             std::ranges::any_of(tag.poses.neutral, [&](const RigPoseValue& value) { return erased(value.owner); });
    });
  };
  bool fields_removed{};
  for (std::size_t index = 0; index < stacks.size(); ++index) {
    if (!affected(std::as_const(stacks)[index])) continue;
    auto& stack = stacks[index];
    for (auto& tag : stack.tags) {
      for (auto& target : tag.targets)
        if ((!target.object.empty() && erased(target.object)) || (target.pin && erased(target.pin->part))) {
          if (erased(target.object)) {
            target.object = {};
            target.track.reset();
          }
          target.pin.reset();
        }
      for (auto* object : {&tag.ik.end_bone, &tag.ik.end_target, &tag.ik.bend_target})
        if (!object->empty() && erased(*object)) *object = {};
      erase_rig_pose_references(tag.poses, erased);
    }
    fields_removed |= std::erase_if(stack.fields, erased_source) > 0;
  }
  if (fields_removed)
    std::erase_if(doc().mutable_animation_tracks(), [&](const auto& track) {
      return track.property.starts_with("field.layer.") && !animatable_property_type(doc(), track.owner, track.property);
    });
}
}  // namespace vecto::core
