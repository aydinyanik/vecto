#include "vecto/core/constraint_commands.hpp"

#include "constraint_offsets.hpp"
#include "vecto/core/surface_material.hpp"
#include "tracking_links.hpp"
#include "rig_pose_capture.hpp"

#include "vecto/core/authored_property.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace vecto::core {
namespace {
bool inside(const Document& document, const Uuid& node, const Uuid& ancestor) {
  std::size_t depth{};
  for (auto cursor = std::optional{node}; cursor && depth < 4096; cursor = document.parent_of(*cursor), ++depth)
    if (*cursor == ancestor) return true;
  return false;
}
bool editable_owner(const Document& document, const Uuid& owner) {
  return valid_constraint_owner(document, owner) && !document.effective_lock(owner, LockScope::full_branch) &&
         !document.effective_lock(owner, LockScope::transform);
}
bool matches(AnimationValueType type, const AnimationValue& value) noexcept {
  switch (type) {
    case AnimationValueType::number: return std::holds_alternative<double>(value);
    case AnimationValueType::integer: return std::holds_alternative<std::int64_t>(value);
    case AnimationValueType::boolean: return std::holds_alternative<bool>(value);
    case AnimationValueType::text: return std::holds_alternative<std::string>(value);
    default: return false;
  }
}
std::optional<AnimationValue> animation_value(const PropertyValue& value) {
  if (const auto* number = std::get_if<double>(&value)) return *number;
  if (const auto* flag = std::get_if<bool>(&value)) return *flag;
  if (const auto* text = std::get_if<std::string>(&value)) return *text;
  return std::nullopt;
}
// The parent space of a node (its parent's world, else its artboard's).
std::optional<AffineTransform> parent_world(const Document& document, const Uuid& id) {
  if (const auto parent = document.parent_of(id)) return document.world_matrix(*parent);
  const auto* board = document.owning_artboard(id);
  if (!board) return std::nullopt;
  return affine_from(board->transform);
}
Point pivot_of(const Document& document, const Uuid& id) {
  const auto* transform = document.transform_of(id);
  return transform ? transform->origin : Point{};
}
}  // namespace

std::vector<Uuid> ConstraintCommands::eligible_owners() const {
  std::vector<Uuid> owners;
  for (const auto& id : editor_.session_.selection.ordered)
    if (editable_owner(editor_.session_.document, id)) owners.push_back(id);
  return owners;
}

// A new Limit tag's ranges hold the owner's current world pose (positions ±100 px,
// rotation ±45°, scale between half and double), so adding it never moves the object.
static void limit_around_pose(const EditorCore& editor, const Uuid& owner, ConstraintTagSettings& settings) {
  const auto& shown = editor.session.displayed_document();
  auto world = shown.world_matrix(owner);
  if (!world) return;
  // World Limit ranges are artboard coordinates, free of the board's overview placement.
  if (const auto* board = shown.owning_artboard(owner))
    if (const auto board_inverse = inverse(affine_from(board->transform)))
      world = compose(*board_inverse, *world);
  const auto pose = constraint_pose(*world, pivot_of(shown, owner));
  settings.position_x_min = pose.position.x - 100;
  settings.position_x_max = pose.position.x + 100;
  settings.position_y_min = pose.position.y - 100;
  settings.position_y_max = pose.position.y + 100;
  settings.rotation_min = pose.rotation - 45;
  settings.rotation_max = pose.rotation + 45;
  const auto range = [](double scale, double& minimum, double& maximum) {
    minimum = std::min(scale * 0.5, scale * 2);
    maximum = std::max(scale * 0.5, scale * 2);
  };
  range(pose.scale.x, settings.scale_x_min, settings.scale_x_max);
  range(pose.scale.y, settings.scale_y_min, settings.scale_y_max);
}

// A new Spring Chain's End Bone: down the root's single line of Bones (ordinary Groups
// may sit between them) until a Bone has no child Bone or several.
static Uuid default_chain_end(const Document& document, const Uuid& root) {
  auto end = root;
  for (std::size_t bones = 1; bones < kMaximumIkChainBones; ++bones) {
    std::vector<Uuid> found;
    const auto search = [&](auto&& self, const Uuid& node) -> void {
      if (const auto* children = document.children_of(node))
        for (const auto& child : *children) {
          if (found.size() > 1) return;
          if (bone_of(document, child)) found.push_back(child);
          else if (document.find_group(child)) self(self, child);
        }
    };
    search(search, end);
    if (found.size() != 1) break;
    end = found.front();
  }
  return end == root ? Uuid{} : end;
}

ActionResult ConstraintCommands::add_tags(ObjectConstraintKind kind) {
  if (kind == ObjectConstraintKind::ik_chain) return {false, "Add IK Chains with Objects › Rig › Add IK"};
  auto owners = eligible_owners();
  if (owners.empty()) return {false, "Select the unlocked objects to constrain"};
  const auto& document = editor_.session_.document;
  if (kind == ObjectConstraintKind::stabilize)
    for (const auto& owner : owners)
      if (const auto problem = stabilize_owner_problem(document, owner); !problem.empty()) return {false, problem};
  // Spring Chains: (root, end Bone) per tag.
  std::vector<Uuid> ends(owners.size());
  if (kind == ObjectConstraintKind::spring_chain) {
    if (!std::ranges::all_of(owners, [&](const Uuid& owner) { return bone_of(document, owner) != nullptr; }))
      return {false, "Spring Chains belong on Bones: select the root Bone of a tail or strand"};
    if (const auto pair = owners.size() == 2 ? rig_chain_pair(document, owners[0], owners[1]) : std::nullopt) {
      owners = {pair->first};
      ends = {pair->second};
    } else {
      for (std::size_t i = 0; i < owners.size(); ++i) ends[i] = default_chain_end(document, owners[i]);
    }
  }
  // A new tag waits for its target, which the Attributes sampler assigns.
  auto candidate = editor_.session_.document;
  std::vector<Uuid> created;
  for (std::size_t index = 0; index < owners.size(); ++index) {
    const auto& owner = owners[index];
    const auto* stack = candidate.object_constraints.find(owner);
    auto tags = stack ? stack->tags : std::vector<ConstraintTag>{};
    ConstraintTag tag;
    tag.id = make_uuid_v7();
    tag.kind = kind;
    tag.name = std::string(object_constraint_kind_label(kind));
    if (kind == ObjectConstraintKind::limit || kind == ObjectConstraintKind::track || kind == ObjectConstraintKind::landmark ||
        constraint_kind_has_history(kind))
      tag.channels = constraint_default_channels(kind);
    if (kind == ObjectConstraintKind::limit) limit_around_pose(editor_, owner, tag.settings);
    if (kind == ObjectConstraintKind::stabilize) start_stabilize_tag(editor_, owner, tag);
    tag.ik.end_bone = ends[index];
    // A Poses tag starts from the rig's current values as Neutral.
    if (kind == ObjectConstraintKind::poses) {
      tag.poses.neutral = keyed_pose_values(editor_, owner);
      if (tag.poses.neutral.size() > kMaximumRigPoseValues)
        return {false, "This hierarchy has too many poseable values: add Poses to a smaller part, such as the face"};
    }
    if (constraint_kind_has_targets(kind)) {
      ConstraintTarget entry;
      entry.id = make_uuid_v7();
      tag.targets.push_back(entry);
    }
    tags.push_back(std::move(tag));
    created.push_back(tags.back().id);
    if (!candidate.object_constraints.set(owner, std::move(tags))) return {false, "Cannot add a constraint to a locked object"};
  }
  const auto result = editor_.structural_action(
      std::string("Add ") + std::string(object_constraint_kind_label(kind)) +
          (kind == ObjectConstraintKind::poses ? " Tag" : " Constraint"),
      [&] { editor_.session_.document = std::move(candidate); return true; });
  if (result.ok) {
    editor_.session_.selected_constraint_tags = std::move(created);
    editor_.session_.selected_effect.reset();
    editor_.session_.selected_point_tag.reset();
  }
  return result;
}

ActionResult ConstraintCommands::move_tag(const Uuid& tag, std::size_t index) {
  const auto owner = editor_.session_.document.object_constraints.owner_of_tag(tag);
  if (!owner) return {false, "Constraint no longer exists"};
  auto tags = editor_.session_.document.object_constraints.find(*owner)->tags;
  const auto from = static_cast<std::size_t>(std::ranges::find(tags, tag, &ConstraintTag::id) - tags.begin());
  index = std::min(index, tags.size() - 1);
  if (from == index) return {true, {}};
  auto moved = std::move(tags[from]);
  tags.erase(tags.begin() + static_cast<std::ptrdiff_t>(from));
  tags.insert(tags.begin() + static_cast<std::ptrdiff_t>(index), std::move(moved));
  return editor_.structural_action("Reorder Constraint",
      [&] { return editor_.session_.document.object_constraints.set(*owner, std::move(tags)); });
}

// Strength Field layers belong to the tag's behavior though they live in its owner's Field
// list (constraints.md): the layers targeting `tag` follow it to `destination` with their
// animation. A move strips the tag's targets from the source, dropping layers left empty.
static bool transfer_strength_layers(Document& candidate, const Uuid& source, const Uuid& destination, const Uuid& tag,
                                     const std::vector<std::pair<std::string, Uuid>>& renamed, bool copy,
                                     const std::vector<FieldAssignment>& source_layers,
                                     const std::vector<AnimationTrack>& previous_tracks) {
  const auto prefix = std::string(kConstraintTagPrefix) + tag.text() + ".";
  const auto targets_tag = [&](const std::string& property) { return property.starts_with(prefix); };
  std::vector<std::pair<Uuid, Uuid>> layer_ids;  // source layer -> its destination copy
  const auto copy_of = [&](const Uuid& id) {
    return std::ranges::find(layer_ids, id, &std::pair<Uuid, Uuid>::first);
  };
  std::vector<FieldAssignment> transferred;
  for (const auto& layer : source_layers) {
    if (!std::ranges::any_of(layer.target_properties, targets_tag)) continue;
    // A nested layer acts only inside its group (field_layers_for_target).
    if (layer.parent_id && copy_of(*layer.parent_id) == layer_ids.end()) continue;
    auto value = layer;
    value.id = make_uuid_v7();
    if (layer.parent_id) value.parent_id = copy_of(*layer.parent_id)->second;
    std::erase_if(value.target_properties, [&](const auto& property) { return !targets_tag(property); });
    for (auto& property : value.target_properties)
      for (const auto& [old, replacement] : renamed)
        if (const auto offset = property.find(old); offset != std::string::npos)
          property.replace(offset, old.size(), replacement.text());
    layer_ids.emplace_back(layer.id, value.id);
    transferred.push_back(std::move(value));
  }
  if (transferred.empty()) return true;
  const auto* existing = field_layers(candidate, destination);
  auto layers = existing ? *existing : std::vector<FieldAssignment>{};
  layers.insert(layers.end(), transferred.begin(), transferred.end());
  if (!candidate.set_field_layers(destination, std::move(layers))) return false;
  for (const auto& track : previous_tracks) {
    if (track.owner != source) continue;
    for (const auto& [old, replacement] : layer_ids) {
      const auto old_prefix = field_layer_property(old, "");
      if (!track.property.starts_with(old_prefix)) continue;
      const auto property = field_layer_property(replacement, "") + track.property.substr(old_prefix.size());
      if (!candidate.paste_animation_track(track, {destination, property})) return false;
    }
  }
  if (copy) return true;
  // The source's constraint Field list left with its last tag; nothing remains to strip.
  const auto* remaining = field_layers(candidate, source);
  if (!remaining) return true;
  auto stripped = *remaining;
  std::vector<std::string> erased;
  for (auto index = stripped.size(); index-- > 0;) {
    auto& layer = stripped[index];
    if (copy_of(layer.id) == layer_ids.end()) continue;
    std::erase_if(layer.target_properties, targets_tag);
    // Children follow their groups, so a reverse walk drops empty children first.
    const bool parent = std::ranges::any_of(stripped, [&](const auto& other) { return other.parent_id == layer.id; });
    if (!layer.target_properties.empty() || parent) continue;
    erased.push_back(field_layer_property(layer.id, ""));
    stripped.erase(stripped.begin() + static_cast<std::ptrdiff_t>(index));
  }
  if (!candidate.set_field_layers(source, std::move(stripped))) return false;
  std::vector<Uuid> stale;
  for (const auto& track : candidate.container_animation_tracks())
    if (track.owner == source &&
        std::ranges::any_of(erased, [&](const auto& layer) { return track.property.starts_with(layer); }))
      stale.push_back(track.id);
  return std::ranges::all_of(stale, [&](const Uuid& id) { return candidate.delete_animation_track(id); });
}

ActionResult ConstraintCommands::transfer_tag(const Uuid& tag, const Uuid& destination, bool copy) {
  auto candidate = editor_.session_.document;
  const auto owner = candidate.object_constraints.owner_of_tag(tag);
  if (!owner) return {false, "Constraint no longer exists"};
  if (*owner == destination && !copy) return {true, {}};
  if (!editable_owner(candidate, destination)) return {false, "Drop the constraint on an unlocked object"};
  auto value = *candidate.object_constraints.tag(tag);
  if (std::ranges::any_of(value.targets, [&](const auto& target) {
        return !target.object.empty() && (inside(candidate, target.object, destination) ||
                                          candidate.owning_artboard(target.object) != candidate.owning_artboard(destination));
      }))
    return {false, "That object is a target of this constraint or on another artboard"};
  const auto previous_tracks = candidate.base_animation_tracks();
  const auto* owner_layers = field_layers(candidate, *owner);
  const auto previous_layers = owner_layers ? *owner_layers : std::vector<FieldAssignment>{};
  std::vector<std::pair<std::string, Uuid>> renamed;
  if (copy) {
    std::vector<ConstraintTag> one{value};
    renew_constraint_identities(one, renamed);
    value = std::move(one.front());
  } else {
    auto remaining = candidate.object_constraints.find(*owner)->tags;
    std::erase_if(remaining, [&](const auto& item) { return item.id == tag; });
    // Keep the moved tag's tracks: they follow it to the destination below.
    if (!candidate.object_constraints.set(*owner, std::move(remaining))) return {false, "The constraint's object is locked"};
  }
  const auto* stack = candidate.object_constraints.find(destination);
  auto tags = stack ? stack->tags : std::vector<ConstraintTag>{};
  tags.push_back(value);
  if (!candidate.object_constraints.set(destination, std::move(tags))) return {false, "Cannot add the constraint there"};
  // Animation follows the tag: moved tracks change owner, copied ones get the new identities.
  const auto prefix = std::string(kConstraintTagPrefix) + tag.text() + ".";
  for (const auto& track : previous_tracks) {
    if (track.owner != *owner || !track.property.starts_with(prefix)) continue;
    auto moved = track;
    moved.owner = destination;
    for (const auto& [old, replacement] : renamed)
      if (const auto offset = moved.property.find(old); offset != std::string::npos)
        moved.property.replace(offset, old.size(), replacement.text());
    if (copy) {
      moved.id = make_uuid_v7();
      for (auto& key : moved.keys) key.id = make_uuid_v7();
    }
    if (!candidate.paste_animation_track(moved, {destination, moved.property})) return {false, "Cannot move the constraint's animation"};
  }
  if (!transfer_strength_layers(candidate, *owner, destination, tag, renamed, copy, previous_layers, previous_tracks))
    return {false, "Cannot move the constraint's Strength Fields"};
  const auto result = editor_.structural_action(copy ? "Copy Constraint" : "Move Constraint",
      [&] { editor_.session_.document = std::move(candidate); return true; });
  return result;
}

ActionResult ConstraintCommands::set_target_selection(const Uuid& tag, const Uuid& entry, const Uuid& selection) {
  const auto owner = editor_.session_.document.object_constraints.owner_of_tag(tag);
  if (!owner) return {false, "Constraint no longer exists"};
  auto tags = editor_.session_.document.object_constraints.find(*owner)->tags;
  auto& value = *std::ranges::find(tags, tag, &ConstraintTag::id);
  if (value.kind != ObjectConstraintKind::attach) return {false, "Only Attach constraints pin to Point Selections"};
  const auto found = std::ranges::find(value.targets, entry, &ConstraintTarget::id);
  if (found == value.targets.end()) return {false, "Constraint target no longer exists"};
  if (found->selection == selection) return {true, {}};
  found->selection = selection;
  hold_pose(editor_, *owner, tags, value, *found);
  auto candidate = editor_.session_.document;
  if (!candidate.object_constraints.set(*owner, std::move(tags))) return {false, "Cannot change this constraint"};
  return editor_.structural_action("Set Attach Point Selection",
                                   [&] { editor_.session_.document = std::move(candidate); return true; });
}

ActionResult ConstraintCommands::set_target(const Uuid& tag, const Uuid& entry, const Uuid& object) {
  const auto owner = editor_.session_.document.object_constraints.owner_of_tag(tag);
  if (!owner) return {false, "Constraint no longer exists"};
  auto tags = editor_.session_.document.object_constraints.find(*owner)->tags;
  auto& value = *std::ranges::find(tags, tag, &ConstraintTag::id);
  const auto found = std::ranges::find(value.targets, entry, &ConstraintTarget::id);
  if (found == value.targets.end()) return {false, "Constraint target no longer exists"};
  retarget(editor_, *owner, tags, value, *found, object);
  auto candidate = editor_.session_.document;
  if (!candidate.object_constraints.set(*owner, std::move(tags)))
    return {false, "Choose an object on the same artboard that is not this object or inside it"};
  return editor_.structural_action("Set Constraint Target", [&] { editor_.session_.document = std::move(candidate); return true; });
}

ActionResult ConstraintCommands::create_target(const Uuid& tag, const Uuid& entry) {
  auto& document = editor_.session_.document;
  const auto owner = document.object_constraints.owner_of_tag(tag);
  const auto* value = owner ? document.object_constraints.tag(tag) : nullptr;
  if (!value || std::ranges::find(value->targets, entry, &ConstraintTarget::id) == value->targets.end())
    return {false, "Constraint target no longer exists"};
  if (value->kind == ObjectConstraintKind::path_follow || value->kind == ObjectConstraintKind::attach)
    return {false, "This constraint follows a curve: pick one instead"};
  const bool ahead = value->kind == ObjectConstraintKind::aim || value->kind == ObjectConstraintKind::distance;
  const auto world = editor_.session.displayed_document().world_matrix(*owner);
  const auto space = parent_world(document, *owner);
  const auto local = space ? inverse(*space) : std::nullopt;
  const auto* board = document.owning_artboard(*owner);
  const auto parent = document.parent_of(*owner);
  const auto* siblings = parent ? document.children_of(*parent) : board ? &board->children : nullptr;
  if (!world || !local || !siblings) return {false, "The constraint owner has no artboard space"};
  const auto at = std::ranges::find(*siblings, *owner);
  const HierarchyTarget place{board->id, parent, std::size_t(at - siblings->begin()) + (at == siblings->end() ? 0 : 1)};
  TransformIntent transform;
  transform.position = transform_point(*local, transform_point(*world, {ahead ? 100.0 : 0.0, 0}));
  return editor_.structural_action("Create Constraint Target", [&] {
    auto original = document;
    const auto null = document.create_group(place, transform, "Target");
    if (null.text().empty()) return false;
    editor_.evaluate();  // the held offsets read the new Null where it is shown
    auto tags = document.object_constraints.find(*owner)->tags;
    auto& changed = *std::ranges::find(tags, tag, &ConstraintTag::id);
    retarget(editor_, *owner, tags, changed, *std::ranges::find(changed.targets, entry, &ConstraintTarget::id), null);
    if (document.object_constraints.set(*owner, std::move(tags))) return true;
    document = std::move(original);
    editor_.evaluate();
    return false;
  });
}

ActionResult ConstraintCommands::set_ik_target(const Uuid& tag, bool bend, const Uuid& object) {
  const auto owner = editor_.session_.document.object_constraints.owner_of_tag(tag);
  if (!owner) return {false, "Constraint no longer exists"};
  auto tags = editor_.session_.document.object_constraints.find(*owner)->tags;
  auto& value = *std::ranges::find(tags, tag, &ConstraintTag::id);
  if (value.kind != ObjectConstraintKind::ik_chain) return {false, "Select an IK Chain"};
  (bend ? value.ik.bend_target : value.ik.end_target) = object;
  // A new End Target keeps the hand where it is when Follow Target Rotation is on.
  if (!bend && !object.empty())
    if (const auto offset = ik_end_offset(editor_.session.displayed_document(), value.ik.end_bone, object))
      value.ik.end_offset = *offset;
  auto candidate = editor_.session_.document;
  if (!candidate.object_constraints.set(*owner, std::move(tags)))
    return {false, "Choose an object outside the chain, on the same artboard, that is not the other target"};
  return editor_.structural_action(bend ? "Set Bend Target" : "Set End Target",
                                   [&] { editor_.session_.document = std::move(candidate); return true; });
}

ActionResult ConstraintCommands::set_chain_end(const Uuid& tag, const Uuid& bone) {
  const auto owner = editor_.session_.document.object_constraints.owner_of_tag(tag);
  if (!owner) return {false, "Constraint no longer exists"};
  auto tags = editor_.session_.document.object_constraints.find(*owner)->tags;
  auto& value = *std::ranges::find(tags, tag, &ConstraintTag::id);
  if (value.kind != ObjectConstraintKind::spring_chain) return {false, "Select a Spring Chain"};
  value.ik.end_bone = bone == *owner ? Uuid{} : bone;
  if (!bone.empty() && bone != *owner && rig_chain_bones(editor_.session_.document, *owner, bone).empty())
    return {false, "Pick a Bone below the root Bone, linked through Bones"};
  auto candidate = editor_.session_.document;
  if (!candidate.object_constraints.set(*owner, std::move(tags))) return {false, "Pick a Bone below the root Bone"};
  return editor_.structural_action("Set End Bone", [&] { editor_.session_.document = std::move(candidate); return true; });
}

ActionResult ConstraintCommands::add_target(const Uuid& tag, const Uuid& object) {
  const auto owner = editor_.session_.document.object_constraints.owner_of_tag(tag);
  if (!owner) return {false, "Constraint no longer exists"};
  auto tags = editor_.session_.document.object_constraints.find(*owner)->tags;
  auto& value = *std::ranges::find(tags, tag, &ConstraintTag::id);
  if (!constraint_kind_has_targets(value.kind)) return {false, "This constraint has no targets"};
  ConstraintTarget entry;
  entry.id = make_uuid_v7();
  value.targets.push_back(entry);
  retarget(editor_, *owner, tags, value, value.targets.back(), object);
  auto candidate = editor_.session_.document;
  if (!candidate.object_constraints.set(*owner, std::move(tags)))
    return {false, "Choose an object on the same artboard that is not this object or inside it"};
  return editor_.structural_action("Add Constraint Target", [&] { editor_.session_.document = std::move(candidate); return true; });
}

ActionResult ConstraintCommands::remove_target(const Uuid& tag, const Uuid& entry) {
  const auto owner = editor_.session_.document.object_constraints.owner_of_tag(tag);
  if (!owner) return {false, "Constraint no longer exists"};
  auto tags = editor_.session_.document.object_constraints.find(*owner)->tags;
  auto& value = *std::ranges::find(tags, tag, &ConstraintTag::id);
  if (!std::erase_if(value.targets, [&](const auto& target) { return target.id == entry; }))
    return {false, "Constraint target no longer exists"};
  return editor_.structural_action("Remove Constraint Target",
      [&] { return editor_.session_.document.object_constraints.set(*owner, std::move(tags)); });
}

// The owner's world matrix before `tag`, as last evaluated.
static std::optional<AffineTransform> incoming_of(const EditorCore& editor, const Uuid& owner, const Uuid& tag) {
  const auto* state = constraint_tag_state(editor.frame.constraint_tags(), tag);
  if (state) return state->incoming;
  return editor.session.displayed_document().world_matrix(owner);
}

ActionResult ConstraintCommands::set_offsets(const std::vector<Uuid>& tags) {
  // Attach on bound artwork first re-pins under the incoming pivot.
  auto repinned = editor_.session_.document;
  bool moved = false;
  for (const auto& id : tags) {
    const auto owner = repinned.object_constraints.owner_of_tag(id);
    const auto* tag = repinned.object_constraints.tag(id);
    const auto incoming = owner ? incoming_of(editor_, *owner, id) : std::nullopt;
    if (!tag || (tag->kind != ObjectConstraintKind::attach && tag->kind != ObjectConstraintKind::track) || !incoming ||
        repinned.effective_lock(*owner, LockScope::full_branch) || repinned.effective_lock(*owner, LockScope::transform))
      continue;
    auto stack = repinned.object_constraints.find(*owner)->tags;
    auto& value = *std::ranges::find(stack, id, &ConstraintTag::id);
    // Track tags re-capture their tracks' references here (the fit becomes the identity).
    if (value.kind == ObjectConstraintKind::track) moved |= track_recapture_references(editor_, value);
    else for (auto& target : value.targets) {
      if (target.object.empty() || !target.selection.empty()) continue;
      auto pin = attach_pin(editor_, *owner, *incoming, target.object);
      if (pin == target.pin) continue;
      target.pin = std::move(pin);
      moved = true;
    }
    if (!repinned.object_constraints.set(*owner, std::move(stack))) return {false, "Cannot change this constraint"};
  }
  std::optional<decltype(editor_.snapshot())> before;
  if (moved) {
    before = editor_.snapshot();
    editor_.session_.document = std::move(repinned);
    editor_.evaluate();
  }
  const auto& document = editor_.session_.document;
  const auto& shown = editor_.session.displayed_document();
  std::vector<PropertyEdit> edits;
  for (const auto& id : tags) {
    const auto owner = document.object_constraints.owner_of_tag(id);
    const auto* tag = document.object_constraints.tag(id);
    const auto incoming = owner ? incoming_of(editor_, *owner, id) : std::nullopt;
    if (!tag || !incoming) continue;
    const auto* state = constraint_tag_state(editor_.frame.constraint_tags(), id);
    if (tag->kind == ObjectConstraintKind::distance && state)
      if (const auto distance = held_distance(shown, *owner, *incoming, *tag, *state))
        edits.push_back({constraint_tag_address(id, "distance.distance"), *distance});
    for (const auto& target : tag->targets) {
      const auto held = held_offset(shown, *owner, *incoming, *tag, target, state);
      if (!held) continue;
      edits.push_back({constraint_target_address(id, target.id, kConstraintOffsetX), held->offset_position.x});
      edits.push_back({constraint_target_address(id, target.id, kConstraintOffsetY), held->offset_position.y});
      edits.push_back({constraint_target_address(id, target.id, kConstraintOffsetRotation), held->offset_rotation});
      edits.push_back({constraint_target_address(id, target.id, kConstraintOffsetScaleX), held->offset_scale.x});
      edits.push_back({constraint_target_address(id, target.id, kConstraintOffsetScaleY), held->offset_scale.y});
    }
  }
  if (!before) {
    if (edits.empty()) return {false, "No constraint target to measure"};
    return edit_properties(edits, "Set Constraint Offset");
  }
  // One undo step with the new pins.
  if (const auto applied = apply_properties(edits); !applied.ok) {
    editor_.restore(*before);
    return applied;
  }
  if (!editor_.session_.transaction) editor_.push_history("Set Constraint Offset", *before);
  return {true, {}};
}


ActionResult ConstraintCommands::switch_tags(const std::vector<Uuid>& tags, bool on) {
  if (editor_.session_.transaction) return {false, "Finish the active edit first"};
  const auto& document = editor_.session_.document;
  const auto& shown = editor_.session.displayed_document();
  const auto& states = editor_.frame.constraint_tags();
  // Read before any edit: per owner, the own transform that holds its pose once the
  // tags are off; per tag, the offsets that hold the pose the tag produces now.
  struct Owner final {
    Uuid id;
    std::optional<TransformIntent> local;
  };
  std::vector<Owner> owners;
  std::vector<Uuid> switched;
  std::vector<PropertyEdit> tag_edits;
  for (const auto& id : tags) {
    const auto* tag = document.object_constraints.tag(id);
    const auto owner = document.object_constraints.owner_of_tag(id);
    const auto* state = constraint_tag_state(states, id);
    if (!tag || !owner || !state || tag->kind == ObjectConstraintKind::ik_chain) continue;
    switched.push_back(id);
    if (std::ranges::find(owners, *owner, &Owner::id) == owners.end()) owners.push_back({*owner, {}});
    if (on)
      for (const auto& target : tag->targets)
        if (const auto held = held_offset(shown, *owner, state->solved, *tag, target, state)) offset_edits(tag_edits, id, *held);
    tag_edits.push_back({constraint_tag_address(id, kConstraintStrength), on ? 1.0 : 0.0});
  }
  if (owners.empty()) return {false, "Select constraints other than IK Chains"};
  // Unselected tags between and before the switched ones keep reproducing the pose.
  if (!on)
    for (auto& owner : owners) owner.local = direct_transform(editor_, owner.id, switched);
  const auto before = editor_.snapshot();
  const auto failed = [&](ActionResult result) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  };
  if (!on)
    for (const auto& owner : owners) {
      const auto& local = owner.local;
      if (!local) return failed({false, "The constrained pose has no channel form"});
      if (const auto result = editor_.apply_edits({{std::string(kTransformPositionX), local->position.x},
                                                   {std::string(kTransformPositionY), local->position.y},
                                                   {std::string(kTransformRotation), local->rotation},
                                                   {std::string(kTransformScaleX), local->scale.x},
                                                   {std::string(kTransformScaleY), local->scale.y}},
                                                  {owner.id});
          !result.ok)
        return failed(result);
    }
  if (const auto result = apply_properties(tag_edits); !result.ok) return failed(result);
  editor_.push_history(on ? "Switch to Constraint" : "Switch to Direct", before);
  return {true, {}};
}

ActionResult ConstraintCommands::switch_target(const Uuid& id, const Uuid& entry) {
  const auto& document = editor_.session_.document;
  const auto* tag = document.object_constraints.tag(id);
  const auto owner = document.object_constraints.owner_of_tag(id);
  const auto* state = constraint_tag_state(editor_.frame.constraint_tags(), id);
  if (!tag || !owner || !state) return {false, "Constraint no longer exists"};
  const auto found = std::ranges::find(tag->targets, entry, &ConstraintTarget::id);
  if (found == tag->targets.end()) return {false, "Constraint target no longer exists"};
  const auto held = held_offset(editor_.session.displayed_document(), *owner, state->solved, *tag, *found, state);
  if (!held) return {false, "Pick this target's object first"};
  std::vector<PropertyEdit> edits;
  for (const auto& target : tag->targets)
    edits.push_back({constraint_target_address(id, target.id, kConstraintWeight), target.id == entry ? 1.0 : 0.0});
  offset_edits(edits, id, *held);
  edits.push_back({constraint_tag_address(id, kConstraintStrength), 1.0});
  return edit_properties(edits, "Switch Constraint Target");
}

ActionResult ConstraintCommands::reset_offsets(const std::vector<Uuid>& tags) {
  std::vector<PropertyEdit> edits;
  for (const auto& id : tags)
    if (const auto* tag = editor_.session_.document.object_constraints.tag(id))
      for (const auto& target : tag->targets) {
        edits.push_back({constraint_target_address(id, target.id, kConstraintOffsetX), 0.0});
        edits.push_back({constraint_target_address(id, target.id, kConstraintOffsetY), 0.0});
        edits.push_back({constraint_target_address(id, target.id, kConstraintOffsetRotation), 0.0});
        edits.push_back({constraint_target_address(id, target.id, kConstraintOffsetScaleX), 1.0});
        edits.push_back({constraint_target_address(id, target.id, kConstraintOffsetScaleY), 1.0});
      }
  if (edits.empty()) return {false, "No constraint target to reset"};
  return edit_properties(edits, "Reset Constraint Offset");
}

ActionResult ConstraintCommands::edit_properties(const std::vector<PropertyEdit>& edits, std::string label) {
  return apply_edits(edits, &label);
}

ActionResult ConstraintCommands::apply_properties(const std::vector<PropertyEdit>& edits) {
  return apply_edits(edits, nullptr);
}

ActionResult ConstraintCommands::apply_edits(const std::vector<PropertyEdit>& edits, const std::string* label) {
  auto candidate = editor_.session_.document;
  std::vector<Uuid> owners;
  for (const auto& edit : edits) {
    const auto tag = constraint_tag_of_address(edit.id);
    const auto binding = bind_authored_property(edit.id);
    const auto* material = edit.id.starts_with("surface_material_tag.") && binding.property
        ? candidate.surface_materials.find_tag(binding.ids[0]) : nullptr;
    const auto owner = material ? std::optional{material->owner}
        : tag ? candidate.object_constraints.owner_of_tag(*tag) : std::nullopt;
    if (!owner) return {false, "Constraint no longer exists"};
    if (candidate.effective_lock(*owner, LockScope::full_branch) || candidate.effective_lock(*owner, LockScope::transform))
      return {false, "The constraint's object is locked"};
    auto value = animation_value(edit.value);
    const auto type = animatable_property_type(candidate, *owner, edit.id);
    // Integers (Stabilize's Reference Frame and Smoothing) arrive as whole numbers.
    if (const auto* number = value && type == AnimationValueType::integer ? std::get_if<double>(&*value) : nullptr)
      if (std::isfinite(*number) && std::abs(*number) < 9.0e15) value = std::int64_t(std::llround(*number));
    if (!value || !type || !matches(*type, *value)) return {false, "Unsupported constraint value"};
    if (!binding.property) return {false, "Unknown constraint property"};
    const auto* track = editor_.session_.document.find_container_animation_track(*owner, edit.id);
    if (track ? track->enabled : editor_.timeline_.auto_key) {
      if (!candidate.upsert_animation_key(*owner, edit.id, editor_.timeline_.current_frame, *value,
                                          editor_.timeline_.default_interpolation))
        return {false, "Invalid constraint animation value"};
    } else {
      auto edited = *value;
      if (const auto* number = std::get_if<double>(&edited))
        edited = std::clamp(*number, binding.property->minimum, binding.property->maximum);
      if (!binding.property->write(binding, candidate, *owner, edited)) return {false, "Invalid constraint value"};
    }
    if (std::ranges::find(owners, *owner) == owners.end()) owners.push_back(*owner);
  }
  if (candidate == editor_.session_.document) return {true, {}};
  for (const auto& owner : owners)
    if (candidate.object_constraints.find(owner) && !candidate.object_constraints.commit_values(owner)) return {false, "Invalid constraint value"};
  if (!label) {
    editor_.session_.document = std::move(candidate);
    editor_.evaluate();
    return {true, {}};
  }
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history(*label, before);
  return {true, {}};
}

// The full-Strength tag that last writes the channels `controls` selects, and its
// first weighted target.
static std::optional<ConstraintHandleDrag> handle_drag(const EditorCore& editor, const Uuid& owner,
                                                       bool (*controls)(const ConstraintChannels&),
                                                       bool (*affects)(const ConstraintChannels&)) {
  const auto& shown = editor.session.displayed_document();
  const auto* stack = shown.object_constraints.find(owner);
  if (!stack) return std::nullopt;
  const auto& published = editor.frame.constraint_tags();
  const ConstraintTag* last{};
  for (const auto& tag : stack->tags)
    if (const auto* state = constraint_tag_state(published, tag.id);
        state && state->applied && tag.kind != ObjectConstraintKind::ik_chain &&
        affects(constraint_written_channels(tag)))
      last = &tag;
  // Limit, Distance, Spring and Delay reshape the authored pose: drags edit it.
  const auto offsets = [](ObjectConstraintKind kind) {
    return kind == ObjectConstraintKind::transform || kind == ObjectConstraintKind::parent ||
           kind == ObjectConstraintKind::aim || kind == ObjectConstraintKind::path_follow ||
           kind == ObjectConstraintKind::attach || kind == ObjectConstraintKind::track;
  };
  if (!last || !offsets(last->kind) || !controls(constraint_written_channels(*last))) return std::nullopt;
  if (const auto* state = constraint_tag_state(published, last->id); !state || state->strength < 1 - 1e-9)
    return std::nullopt;
  double total{};
  const ConstraintTarget* chosen{};
  const auto* last_state = constraint_tag_state(published, last->id);
  for (const auto& target : last->targets)
    if (target.weight > 0 && !target.object.empty() && shown.world_matrix(target.object) &&
        (last->kind != ObjectConstraintKind::track || track_target_valid(last_state, target.id))) {  // lost: no share
      total += target.weight;
      if (!chosen) chosen = &target;
    }
  const auto owner_world = shown.world_matrix(owner);
  if (!chosen || !owner_world) return std::nullopt;
  ConstraintHandleDrag drag;
  drag.tag = last->id;
  drag.start = *chosen;
  drag.kind = last->kind;
  drag.origin = pivot_of(shown, owner);
  drag.share = total / chosen->weight;
  drag.rotation_sign = owner_world->a * owner_world->d - owner_world->b * owner_world->c < 0 ? -1 : 1;
  // A target's position offset lives in target space (Parent), the parent's space
  // (local Transform) or the world.
  if (last->kind == ObjectConstraintKind::parent) {
    const auto inverse_target = inverse(*shown.world_matrix(chosen->object));
    if (!inverse_target) return std::nullopt;
    drag.world_to_offset = *inverse_target;
  } else if (last->kind == ObjectConstraintKind::path_follow || last->kind == ObjectConstraintKind::attach) {
    // Curve offsets lie along and across the tangent when aligned.
    const auto* state = constraint_tag_state(published, last->id);
    const auto frame = state ? std::ranges::find(state->targets, chosen->id, &ConstraintTargetState::target)
                             : std::vector<ConstraintTargetState>::const_iterator{};
    const bool stretch = last->kind == ObjectConstraintKind::attach && last->settings.follow_stretch;
    if (last->settings.align || stretch) {
      if (!state || frame == state->targets.end() || !frame->framed) return std::nullopt;
      const double angle = -frame->frame_angle * std::numbers::pi / 180.0;
      const AffineTransform unturn{std::cos(angle), std::sin(angle), -std::sin(angle), std::cos(angle), 0, 0};
      // Follow Stretch offsets lie before the artwork's stretch.
      const auto unstretch = stretch ? inverse(frame->frame_stretch) : std::optional<AffineTransform>{AffineTransform{}};
      if (!unstretch) return std::nullopt;
      drag.world_to_offset = compose(*unstretch, unturn);
      if (!last->settings.align) drag.world_to_offset = compose(*inverse(unturn), drag.world_to_offset);
    }
  } else if (last->kind == ObjectConstraintKind::track) {  // offsets lie along the attach frame's axes
    const auto map = track_offset_map(constraint_tag_state(published, last->id), chosen->id);
    if (!map) return std::nullopt;
    drag.world_to_offset = *map;
  } else if (last->kind == ObjectConstraintKind::transform && last->space == ObjectConstraintSpace::local) {
    const auto parent = parent_world(shown, owner);
    const auto inverse_parent = parent ? inverse(*parent) : std::nullopt;
    if (!inverse_parent) return std::nullopt;
    drag.world_to_offset = *inverse_parent;
  }
  drag.world_to_offset.tx = drag.world_to_offset.ty = 0;
  return drag;
}

std::optional<ConstraintHandleDrag> ConstraintCommands::position_drag(const Uuid& owner) const {
  return handle_drag(editor_, owner, [](const ConstraintChannels& c) { return c.position_x && c.position_y; },
                     [](const ConstraintChannels& c) { return c.position_x || c.position_y; });
}

std::optional<ConstraintHandleDrag> ConstraintCommands::rotation_drag(const Uuid& owner) const {
  const auto rotates = [](const ConstraintChannels& c) { return c.rotation; };
  return handle_drag(editor_, owner, rotates, rotates);
}

std::optional<ConstraintHandleDrag> ConstraintCommands::scale_drag(const Uuid& owner) const {
  return handle_drag(editor_, owner, [](const ConstraintChannels& c) { return c.scale_x && c.scale_y; },
                     [](const ConstraintChannels& c) { return c.scale_x || c.scale_y; });
}

ActionResult ConstraintCommands::drag_scale(const ConstraintHandleDrag& drag, double factor) {
  const auto address = [&](std::string_view member) { return constraint_target_address(drag.tag, drag.start.id, member); };
  if (!(factor > 0)) return {false, "Scale must stay positive"};
  // Weighted targets blend scale in log space: this target's share of the blend needs
  // the factor raised to its share.
  const double scaled = std::pow(factor, drag.share);
  if (drag.kind != ObjectConstraintKind::parent)
    return edit_properties({{address(kConstraintOffsetScaleX), drag.start.offset_scale.x * scaled},
                            {address(kConstraintOffsetScaleY), drag.start.offset_scale.y * scaled}},
                           "Scale Constraint Offset");
  // Parent offsets map the owner into target space: scale them about the owner's pivot.
  TransformIntent about;
  about.position = drag.origin;
  about.scale = {scaled, scaled};
  about.origin = drag.origin;
  auto result = drag.start;
  set_parent_offset(result, compose(constraint_offset_matrix(drag.start), affine_from(about)));
  return edit_properties({{address(kConstraintOffsetX), result.offset_position.x},
                          {address(kConstraintOffsetY), result.offset_position.y},
                          {address(kConstraintOffsetRotation), result.offset_rotation},
                          {address(kConstraintOffsetScaleX), result.offset_scale.x},
                          {address(kConstraintOffsetScaleY), result.offset_scale.y}},
                         "Scale Constraint Offset");
}

ActionResult ConstraintCommands::drag_position(const ConstraintHandleDrag& drag, Point world_delta) {
  const auto offset = transform_point(drag.world_to_offset, {world_delta.x * drag.share, world_delta.y * drag.share});
  return edit_properties({{constraint_target_address(drag.tag, drag.start.id, kConstraintOffsetX), drag.start.offset_position.x + offset.x},
                          {constraint_target_address(drag.tag, drag.start.id, kConstraintOffsetY), drag.start.offset_position.y + offset.y}},
                         "Move Constraint Offset");
}

ActionResult ConstraintCommands::drag_rotation(const ConstraintHandleDrag& drag, double degrees) {
  const auto address = [&](std::string_view member) { return constraint_target_address(drag.tag, drag.start.id, member); };
  // A Transform offset turns the copied world rotation; a Parent offset turns the owner
  // in its own (possibly mirrored) coordinates.
  if (drag.kind != ObjectConstraintKind::parent)
    return edit_properties({{address(kConstraintOffsetRotation), drag.start.offset_rotation + degrees * drag.share}},
                           "Rotate Constraint Offset");
  const double delta = degrees * drag.share * drag.rotation_sign;
  // Parent offsets map the owner into target space: rotate them about the owner's pivot.
  TransformIntent about;
  about.position = drag.origin;
  about.rotation = delta;
  about.origin = drag.origin;
  auto rotated = drag.start;
  set_parent_offset(rotated, compose(constraint_offset_matrix(drag.start), affine_from(about)));
  return edit_properties({{address(kConstraintOffsetX), rotated.offset_position.x},
                          {address(kConstraintOffsetY), rotated.offset_position.y},
                          {address(kConstraintOffsetRotation), rotated.offset_rotation},
                          {address(kConstraintOffsetScaleX), rotated.offset_scale.x},
                          {address(kConstraintOffsetScaleY), rotated.offset_scale.y}},
                         "Rotate Constraint Offset");
}


}  // namespace vecto::core
