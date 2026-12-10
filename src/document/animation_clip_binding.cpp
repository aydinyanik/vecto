// Clip bindings across characters: ID mapping, duplicated characters and the binding plan that
// applies a source to another compatible character (animation_clip_binding.hpp).
#include "vecto/core/animation_clip_binding.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/custom_property.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/rig_name_match.hpp"
#include "vecto/core/rig_poses.hpp"

#include <algorithm>

namespace vecto::core {
namespace {

constexpr std::size_t kIdLength = 36;
constexpr std::string_view kTransformChannels = "transform.";

// Slot to target, or back, for one ID: through the bindings first, then the embedded IDs.
const Uuid* mapped_id(const AnimationClip& clip, std::string_view id, bool to_target) noexcept {
  for (const auto* list : {&clip.bindings, &clip.embedded})
    for (const auto& entry : *list)
      if ((to_target ? entry.slot : entry.target).text() == id) return to_target ? &entry.target : &entry.slot;
  return nullptr;
}

// Calls `visit` with each ID-sized component of a dotted address.
template <class Visit>
void for_each_address_id(std::string_view address, Visit&& visit) {
  for (std::size_t at = 0; at <= address.size();) {
    auto end = address.find('.', at);
    if (end == std::string_view::npos) end = address.size();
    if (end - at == kIdLength) visit(at, address.substr(at, kIdLength));
    at = end + 1;
  }
}

std::string remapped(const AnimationClip& clip, std::string_view address, bool to_target) {
  std::string result(address);
  for_each_address_id(address, [&](std::size_t at, std::string_view id) {
    if (const auto* other = mapped_id(clip, id, to_target)) result.replace(at, kIdLength, other->text());
  });
  return result;
}

AnimationValue remapped_value(const AnimationClip& clip, AnimationValueType type, AnimationValue value, bool to_target) {
  if (!reference_animation_type(type) || !animation_clip_maps_ids(clip)) return value;
  if (auto* text = std::get_if<std::string>(&value); text && !text->empty())
    if (const auto* other = mapped_id(clip, *text, to_target)) *text = other->text();
  return value;
}

bool inside(const Document& document, const Uuid& id, const Uuid& root) {
  for (std::optional<Uuid> cursor = id; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == root) return true;
  return false;
}

std::string name_of(const Document& document, const Uuid& id) {
  const auto name = document.name_of(id);
  return name.empty() ? std::string("an object") : std::string(name);
}

// The nearest object holding every one of `objects`; none when they are not on one artboard.
std::optional<Uuid> common_root(const Document& document, const std::vector<Uuid>& objects) {
  if (objects.empty()) return std::nullopt;
  std::vector<Uuid> chain;
  for (std::optional<Uuid> cursor = objects.front(); cursor; cursor = document.parent_of(*cursor)) chain.push_back(*cursor);
  std::size_t depth = 0;
  for (const auto& id : objects) {
    std::size_t found = chain.size();
    for (std::optional<Uuid> cursor = id; cursor && found == chain.size(); cursor = document.parent_of(*cursor))
      if (const auto at = std::ranges::find(chain, *cursor); at != chain.end()) found = static_cast<std::size_t>(at - chain.begin());
    if (found == chain.size()) return std::nullopt;
    depth = std::max(depth, found);
  }
  return chain[depth];
}

// The clip the plan names slots from: one placing the source on an existing root, preferably the
// character it was made from (bound to itself).
const AnimationClip* reference_clip(const Document& document, const Uuid& source) {
  const AnimationClip* found = nullptr;
  for (const auto& clip : document.animation_clips()) {
    if (clip.source != source || !document.contains_node(clip.root)) continue;
    if (!animation_clip_maps_ids(clip)) return &clip;
    if (!found) found = &clip;
  }
  return found;
}

// The tag of `to` answering for `tag` of `from`: the one of the same kind and name, otherwise the
// one at the same place among tags of that kind when both objects have as many.
const ConstraintTag* matching_tag(const ObjectConstraints& from, const ObjectConstraints* to, const ConstraintTag& tag) {
  if (!to) return nullptr;
  const ConstraintTag* named = nullptr;
  std::size_t same_name = 0;
  for (const auto& other : to->tags)
    if (other.kind == tag.kind && other.name == tag.name) {
      named = &other;
      ++same_name;
    }
  if (same_name == 1) return named;
  const auto of_kind = [&](const ObjectConstraints& stack) {
    return std::ranges::count_if(stack.tags, [&](const ConstraintTag& other) { return other.kind == tag.kind; });
  };
  if (of_kind(from) != of_kind(*to)) return nullptr;
  std::size_t index = 0;
  for (const auto& other : from.tags) {
    if (&other == &tag) break;
    if (other.kind == tag.kind) ++index;
  }
  for (const auto& other : to->tags)
    if (other.kind == tag.kind && index-- == 0) return &other;
  return nullptr;
}

// What `id`, a part of `from` (a constraint tag, its target or pose, or a custom property), is on
// `to`; none when `to` has no such part.
std::optional<Uuid> matching_part(const Document& document, const Uuid& from, const Uuid& to, std::string_view id) {
  if (const auto* stack = document.object_constraints.find(from)) {
    const auto* other_stack = document.object_constraints.find(to);
    for (const auto& tag : stack->tags) {
      const bool is_tag = tag.id.text() == id;
      const auto target = std::ranges::find_if(tag.targets, [&](const ConstraintTarget& entry) { return entry.id.text() == id; });
      const auto pose = std::ranges::find_if(tag.poses.poses, [&](const RigPose& entry) { return entry.id.text() == id; });
      if (!is_tag && target == tag.targets.end() && pose == tag.poses.poses.end()) continue;
      const auto* other = matching_tag(*stack, other_stack, tag);
      if (!other) return std::nullopt;
      if (is_tag) return other->id;
      if (target != tag.targets.end()) {
        const auto index = static_cast<std::size_t>(target - tag.targets.begin());
        if (other->targets.size() != tag.targets.size()) return std::nullopt;
        return other->targets[index].id;
      }
      const auto named = std::ranges::count_if(other->poses.poses, [&](const RigPose& entry) { return entry.name == pose->name; });
      if (named != 1) return std::nullopt;
      return std::ranges::find_if(other->poses.poses, [&](const RigPose& entry) { return entry.name == pose->name; })->id;
    }
  }
  if (const auto* record = document.custom_properties.of(from)) {
    const auto found = std::ranges::find_if(record->properties, [&](const CustomProperty& entry) { return entry.id.text() == id; });
    if (found != record->properties.end()) {
      const auto* other = document.custom_properties.of(to);
      if (!other) return std::nullopt;
      const CustomProperty* only = nullptr;
      for (const auto& entry : other->properties)
        if (entry.name == found->name && entry.type == found->type) {
          if (only) return std::nullopt;
          only = &entry;
        }
      if (only) return only->id;
    }
  }
  return std::nullopt;
}

}  // namespace

bool animation_clip_maps_ids(const AnimationClip& clip) noexcept {
  return !clip.embedded.empty() ||
         std::ranges::any_of(clip.bindings, [](const AnimationClipBinding& entry) { return entry.slot != entry.target; });
}

std::string animation_clip_target_property(const AnimationClip& clip, std::string_view slot_property) {
  return animation_clip_maps_ids(clip) ? remapped(clip, slot_property, true) : std::string(slot_property);
}

std::string animation_clip_slot_property(const AnimationClip& clip, std::string_view target_property) {
  return animation_clip_maps_ids(clip) ? remapped(clip, target_property, false) : std::string(target_property);
}

AnimationValue animation_clip_target_value(const AnimationClip& clip, AnimationValueType type, AnimationValue value) {
  return remapped_value(clip, type, std::move(value), true);
}

AnimationValue animation_clip_slot_value(const AnimationClip& clip, AnimationValueType type, AnimationValue value) {
  return remapped_value(clip, type, std::move(value), false);
}

std::optional<AnimationClip> animation_clip_for_copy(const Document& document, const AnimationClip& clip,
                                                     const std::unordered_map<std::string, Uuid>& copied) {
  const auto root = copied.find(clip.root.text());
  if (root == copied.end()) return std::nullopt;
  // A Retarget Map joins two particular characters; a copy needs its own map.
  if (clip.retarget_map) return std::nullopt;
  // A layer moves objects inside its root only.
  if (clip.layer) {
    const auto* layer = document.find_animation_layer(*clip.layer);
    if (!layer || !inside(document, root->second, layer->root)) return std::nullopt;
  }
  AnimationClip copy = clip;
  copy.id = make_uuid_v7();
  copy.root = root->second;
  copy.bindings.clear();
  copy.embedded.clear();
  for (const auto& binding : clip.bindings)
    if (const auto found = copied.find(binding.target.text()); found != copied.end())
      copy.bindings.push_back({binding.slot, found->second});
  // IDs inside addresses and values: what each names on the original, renewed on the copy.
  const auto add = [&](std::string_view id) {
    const auto listed = [&](const std::vector<AnimationClipBinding>& list) {
      return std::ranges::any_of(list, [&](const AnimationClipBinding& entry) { return entry.slot.text() == id; });
    };
    if (listed(copy.bindings) || listed(copy.embedded)) return;
    const auto* on_original = mapped_id(clip, id, true);
    const std::string original = on_original ? on_original->text() : std::string(id);
    if (const auto found = copied.find(original); found != copied.end() && found->second.text() != id)
      copy.embedded.push_back({Uuid{id}, found->second});
  };
  if (const auto* source = document.find_animation_source(clip.source))
    for (const auto& track : source->tracks) {
      for_each_address_id(track.property, [&](std::size_t, std::string_view id) { add(id); });
      if (reference_animation_type(track.value_type))
        for (const auto& key : track.keys)
          if (const auto* text = std::get_if<std::string>(&key.value); text && text->size() == kIdLength) add(*text);
    }
  return copy;
}

std::string_view animation_clip_slot_status_name(AnimationClipSlotStatus status) noexcept {
  switch (status) {
    case AnimationClipSlotStatus::matched: return "matched";
    case AnimationClipSlotStatus::chosen: return "chosen";
    case AnimationClipSlotStatus::missing: return "missing";
    case AnimationClipSlotStatus::ambiguous: return "ambiguous";
    case AnimationClipSlotStatus::shared: return "shared";
    case AnimationClipSlotStatus::deleted: return "deleted";
  }
  return "missing";
}

AnimationClipBindingPlan animation_clip_binding_plan(const Document& document, const Uuid& source_id, const Uuid& root,
                                                     const std::vector<AnimationClipBinding>& chosen) {
  AnimationClipBindingPlan plan;
  plan.source = source_id;
  plan.root = root;
  const auto* source = document.find_animation_source(source_id);
  if (!source) {
    plan.refusal = "That clip source no longer exists.";
    return plan;
  }
  if (!document.object_of(root)) {
    plan.refusal = "Select the character to apply the clip to.";
    return plan;
  }
  const auto* reference = reference_clip(document, source_id);
  // The object a slot plays in the reference clip; a source no clip places names its slots.
  const auto reference_of = [&](const Uuid& slot) -> std::optional<Uuid> {
    if (!reference) return slot;
    const auto* binding = animation_clip_binding_for_slot(*reference, slot);
    return binding ? std::optional{binding->target} : std::nullopt;
  };

  // The slots the source animates, in source order, with how many channels each holds.
  std::vector<std::pair<Uuid, std::size_t>> needed;
  const auto need = [&](const Uuid& slot, std::size_t channels) {
    const auto found = std::ranges::find(needed, slot, &std::pair<Uuid, std::size_t>::first);
    if (found == needed.end()) needed.emplace_back(slot, channels);
    else found->second += channels;
  };
  for (const auto& track : source->tracks)
    if (!track.keys.empty()) need(track.owner, 1);
  for (const auto& sheet : source->sheets) {
    if (sheet.exposures.empty()) continue;
    need(sheet.layer, 1);
    for (const auto& exposure : sheet.exposures)
      if (!exposure.drawing.text().empty()) need(exposure.drawing, 0);
  }
  if (needed.empty()) {
    plan.refusal = "This source holds no keys.";
    return plan;
  }
  if (reference) {
    plan.reference_root = reference->root;
  } else {
    std::vector<Uuid> existing;
    for (const auto& [slot, channels] : needed)
      if (document.contains_node(slot)) existing.push_back(slot);
    if (existing.size() != needed.size()) {
      plan.refusal = "An object this source animates no longer exists, so its parts have no names to match.";
      return plan;
    }
    plan.reference_root = common_root(document, existing).value_or(existing.front());
  }

  // The same character binds as its clip does.
  if (root == plan.reference_root) {
    plan.same_character = true;
    if (reference) {
      plan.bindings = reference->bindings;
      plan.embedded = reference->embedded;
    }
    for (const auto& [slot, channels] : needed) {
      AnimationClipSlotRow row;
      row.slot = slot;
      row.channels = channels;
      const auto object = reference_of(slot);
      if (object && document.contains_node(*object)) {
        row.reference = *object;
        row.name = name_of(document, *object);
        row.target = *object;
        row.status = AnimationClipSlotStatus::matched;
        if (!reference) plan.bindings.push_back({slot, slot});
      } else {
        row.status = AnimationClipSlotStatus::deleted;
        if (plan.refusal.empty()) plan.refusal = "An object this clip animates no longer exists on " + name_of(document, root) + ".";
      }
      plan.rows.push_back(std::move(row));
    }
    return plan;
  }
  if (inside(document, root, plan.reference_root) || inside(document, plan.reference_root, root)) {
    plan.refusal = name_of(document, root) + " is part of " + name_of(document, plan.reference_root) +
                   ", which this clip already plays. Apply Clip goes to another character.";
    return plan;
  }

  const auto target_scope = rig_pose_scope(document, root);
  std::vector<Uuid> candidates(target_scope.begin() + 1, target_scope.end());
  const RigNameMatcher matcher(document, candidates);
  // Reference object to target: the root to the root, picks first, then names.
  std::unordered_map<std::uint32_t, Uuid> targets;
  const auto pick = [&](const Uuid& slot) -> const AnimationClipBinding* {
    const auto found = std::ranges::find(chosen, slot, &AnimationClipBinding::slot);
    return found == chosen.end() ? nullptr : &*found;
  };
  for (const auto& [slot, channels] : needed) {
    AnimationClipSlotRow row;
    row.slot = slot;
    row.channels = channels;
    const auto object = reference_of(slot);
    if (!object || !document.contains_node(*object)) {
      row.status = AnimationClipSlotStatus::deleted;
      plan.rows.push_back(std::move(row));
      continue;
    }
    row.reference = *object;
    row.name = name_of(document, *object);
    if (const auto* picked = pick(slot)) {
      if (!inside(document, picked->target, root) || !document.contains_node(picked->target)) {
        plan.refusal = name_of(document, picked->target) + " is not part of " + name_of(document, root) + ".";
        return plan;
      }
      row.target = picked->target;
      row.status = AnimationClipSlotStatus::chosen;
    } else if (*object == plan.reference_root) {
      row.target = root;
      row.status = AnimationClipSlotStatus::matched;
    } else {
      auto match = matcher.match(document, *object);
      row.target = match.match;
      row.candidates = std::move(match.candidates);
      row.status = row.target ? AnimationClipSlotStatus::matched
                   : row.candidates.empty() ? AnimationClipSlotStatus::missing
                                            : AnimationClipSlotStatus::ambiguous;
    }
    plan.rows.push_back(std::move(row));
  }
  // One object cannot answer for two slots.
  for (auto& row : plan.rows) {
    if (!row.target) continue;
    const auto same = std::ranges::count_if(plan.rows, [&](const AnimationClipSlotRow& other) { return other.target == row.target; });
    if (same > 1) row.status = AnimationClipSlotStatus::shared;
  }
  for (const auto& row : plan.rows) {
    if (!row.target || row.status == AnimationClipSlotStatus::shared) continue;
    plan.bindings.push_back({row.slot, *row.target});
    targets.emplace(row.reference.handle(), *row.target);
  }
  // Unanimated objects of the reference clip bind too when they match, so Edit Source reaches them.
  if (reference)
    for (const auto& binding : reference->bindings) {
      if (std::ranges::find(plan.bindings, binding.slot, &AnimationClipBinding::slot) != plan.bindings.end() ||
          !document.contains_node(binding.target) || binding.target == plan.reference_root)
        continue;
      const auto match = pick(binding.slot) ? std::optional{pick(binding.slot)->target} : matcher.match(document, binding.target).match;
      if (!match || std::ranges::find(plan.bindings, *match, &AnimationClipBinding::target) != plan.bindings.end()) continue;
      plan.bindings.push_back({binding.slot, *match});
      targets.emplace(binding.target.handle(), *match);
    }

  // IDs inside addresses and values, seen through the reference clip, found on the target.
  AnimationClip mapping;
  mapping.bindings = plan.bindings;
  const auto resolve = [&](std::string_view id, const Uuid& from, const Uuid& to) -> bool {
    if (mapped_id(mapping, id, true)) return true;
    const auto* seen = reference ? mapped_id(*reference, id, true) : nullptr;
    const Uuid original = seen ? *seen : Uuid{id};
    if (document.contains_node(original)) {
      // Objects outside the character stay as they are.
      if (!inside(document, original, plan.reference_root)) return true;
      const auto found = targets.find(original.handle());
      if (found == targets.end()) return false;
      mapping.embedded.push_back({Uuid{id}, found->second});
      return true;
    }
    const auto part = matching_part(document, from, to, original.text());
    if (!part) return false;
    if (part->text() != id) mapping.embedded.push_back({Uuid{id}, *part});
    return true;
  };
  for (const auto& track : source->tracks) {
    if (track.keys.empty()) continue;
    const auto row = std::ranges::find(plan.rows, track.owner, &AnimationClipSlotRow::slot);
    if (row == plan.rows.end() || !row->target || row->status == AnimationClipSlotStatus::shared) continue;
    const auto target = *row->target;
    bool resolved = true;
    for_each_address_id(track.property, [&](std::size_t, std::string_view id) {
      resolved = resolve(id, row->reference, target) && resolved;
    });
    if (reference_animation_type(track.value_type))
      for (const auto& key : track.keys)
        if (const auto* text = std::get_if<std::string>(&key.value); text && !text->empty())
          resolved = resolve(*text, row->reference, target) && resolved;
    const auto property = remapped(mapping, track.property, true);
    if (!resolved) {
      plan.unresolved.push_back(name_of(document, target) + ": " + property + " names a part " +
                                name_of(document, target) + " does not have.");
      continue;
    }
    if (animatable_property_type(document, target, property) != track.value_type) {
      plan.unresolved.push_back(name_of(document, target) + " has no " + property + " to play.");
      continue;
    }
    if (row->reference == plan.reference_root && property.starts_with(kTransformChannels))
      plan.root_channels.push_back(property);
  }
  for (const auto& sheet : source->sheets) {
    const auto row = std::ranges::find(plan.rows, sheet.layer, &AnimationClipSlotRow::slot);
    if (sheet.exposures.empty() || row == plan.rows.end() || !row->target) continue;
    const auto* group = document.find_group(*row->target);
    if (!group || !group->drawing_sheet)
      plan.unresolved.push_back(name_of(document, *row->target) + " is not a Drawing Layer, so it cannot show drawings.");
  }
  plan.embedded = std::move(mapping.embedded);

  for (const auto& row : plan.rows) {
    if (!plan.refusal.empty()) break;
    switch (row.status) {
      case AnimationClipSlotStatus::deleted:
        plan.refusal = "An object this source animates no longer exists, so it has no name to match.";
        break;
      case AnimationClipSlotStatus::missing:
        plan.refusal = name_of(document, root) + " has no object named " + row.name + ". Pick one for it.";
        break;
      case AnimationClipSlotStatus::ambiguous:
        plan.refusal = "Several objects of " + name_of(document, root) + " are named " + row.name + ". Pick one for it.";
        break;
      case AnimationClipSlotStatus::shared:
        plan.refusal = name_of(document, *row.target) + " answers for two parts of the clip. Pick another for one of them.";
        break;
      case AnimationClipSlotStatus::matched:
      case AnimationClipSlotStatus::chosen:
        break;
    }
  }
  if (plan.refusal.empty() && !plan.unresolved.empty()) plan.refusal = plan.unresolved.front();
  return plan;
}

}  // namespace vecto::core
