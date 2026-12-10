#include "vecto/core/mask_object.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/transform_prefix_space.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace vecto::core {

bool valid_mask_object(const MaskObjectIntent& value) noexcept {
  const auto& m = value.anchor;
  return std::isfinite(m.a) && std::isfinite(m.b) && std::isfinite(m.c) && std::isfinite(m.d) &&
      std::isfinite(m.tx) && std::isfinite(m.ty) && inverse(m) && valid_mask(value.mask) &&
      !mask_follow_name(value.follow).empty() && value.children.empty() &&
      value.source != std::optional{value.id} && value.link != std::optional{value.id} &&
      std::ranges::none_of(value.mattes, [](const std::string& name) { return name.empty(); });
}

bool valid_mask_object_value(std::string_view property, const AnimationValue& value) noexcept {
  const auto* text = std::get_if<std::string>(&value);
  if (property == kMaskObjectOperation) return text && parse_mask_enum<MaskOperation>(*text);
  if (property == kMaskObjectInterpretation) return text && parse_mask_enum<MaskInterpretation>(*text);
  if (property == kMaskObjectStage) return text && parse_mask_enum<MaskStage>(*text);
  if (property == kMaskObjectFollow) return text && parse_mask_follow(*text);
  if (property == kMaskObjectMattes) return text != nullptr;
  if (property == kMaskObjectInvert || property == kMaskObjectPremultiplied) return std::holds_alternative<bool>(value);
  if (property == kMaskObjectStrength || property == kMaskObjectFeather) {
    const auto* number = std::get_if<double>(&value);
    return number && std::isfinite(*number);
  }
  return true;
}

const MaskObjectIntent& mask_settings_owner(const Document& document, const MaskObjectIntent& mask) noexcept {
  const auto* master = mask.link ? document.masks.find(*mask.link) : nullptr;
  return master && !master->link ? *master : mask;
}

AffineTransform mask_follow_offset(const Document& document, const MaskObjectIntent& mask) noexcept {
  if (mask.follow != MaskFollow::parent) return {};
  const auto world = document.world_matrix(mask.id);
  const auto anchor = inverse(mask.anchor);
  return world && anchor ? compose(*world, *anchor) : AffineTransform{};
}

MaskSettings effective_mask_settings(const Document& document, const MaskObjectIntent& mask) noexcept {
  auto settings = mask.mask;
  const auto& shared = mask_settings_owner(document, mask).mask;
  settings.interpretation = shared.interpretation;
  settings.stage = shared.stage;
  settings.invert = shared.invert;
  settings.feather = shared.feather;
  return settings;
}

std::optional<Uuid> corresponding_style_component(const Document& from, const Uuid& from_owner,
    const Document& to, const Uuid& to_owner, const Uuid& component) noexcept {
  const auto* source = from.appearance.appearance_of(from_owner);
  const auto* target = to.appearance.appearance_of(to_owner);
  if (!source || !target) return std::nullopt;
  for (std::size_t tag = 0; tag < source->style_tags.size() && tag < target->style_tags.size(); ++tag) {
    const auto* from_tag = from.appearance.find_style_tag(source->style_tags[tag]);
    const auto* to_tag = to.appearance.find_style_tag(target->style_tags[tag]);
    const auto* original = from_tag ? from.appearance.find_style_definition(from_tag->definition) : nullptr;
    const auto* copied = to_tag ? to.appearance.find_style_definition(to_tag->definition) : nullptr;
    if (!original || !copied) continue;
    const auto entry = std::ranges::find(original->entries, component, &AppearanceEntry::id);
    if (entry != original->entries.end()) {
      const auto at = std::size_t(entry - original->entries.begin());
      return at < copied->entries.size() ? std::optional{copied->entries[at].id} : std::nullopt;
    }
    const auto effect = std::ranges::find(original->effects, component, &EffectEntry::id);
    if (effect != original->effects.end()) {
      const auto at = std::size_t(effect - original->effects.begin());
      return at < copied->effects.size() ? std::optional{copied->effects[at].id} : std::nullopt;
    }
  }
  return std::nullopt;
}

const std::vector<MaskObjectIntent>& MaskFamily::all() const noexcept { return doc().masks_; }

const MaskObjectIntent* MaskFamily::find(const Uuid& id) const noexcept { return doc().indexed(doc().masks_, id); }

std::vector<const MaskObjectIntent*> MaskFamily::masks_of(const Uuid& owner) const {
  std::vector<const MaskObjectIntent*> result;
  if (doc().masks_.empty()) return result;
  if (const auto* children = doc().children_of(owner))
    for (const auto& child : *children)
      if (const auto* mask = find(child)) result.push_back(mask);
  return result;
}

bool MaskFamily::masks_output(const Uuid& owner) const noexcept {
  if (doc().masks_.empty()) return false;
  const auto* children = doc().children_of(owner);
  return children && std::ranges::any_of(*children, [&](const Uuid& child) {
    const auto* mask = find(child);
    return mask && mask->enabled && !mask->component;
  });
}

bool MaskFamily::valid() const noexcept {
  return std::ranges::all_of(doc().masks_.values(), [&](const MaskObjectIntent& mask) {
    if (!valid_mask_object(mask) || (mask.source && !valid_procedural_reference(doc(), mask.id,
        ProceduralReferenceRule::mask_source, AnimationValue{mask.source->text()}))) return false;
    const auto* master = mask.link ? find(*mask.link) : nullptr;
    return !mask.link || (master && !master->link);
  });
}

Uuid MaskFamily::create(const HierarchyTarget& target, MaskObjectIntent value) {
  const auto* board = doc().find_artboard(target.artboard);
  if (!board || board->locks.contains(LockScope::hierarchy) || !valid_mask_object(value) ||
      (target.parent && (doc().find_instance(*target.parent) || find(*target.parent) ||
                         doc().effective_lock(*target.parent, LockScope::hierarchy, true))))
    return {};
  value.id = make_uuid_v7();
  value.parent.reset();
  value.children.clear();
  doc().append(doc().masks_, value);
  if (!doc().attach(value.id, target)) { doc().pop_back(doc().masks_); return {}; }
  doc().mark_changed({value.id}, true);
  return value.id;
}

std::optional<Uuid> carry_mask_source(Document& document, const MaskObjectIntent& mask, const AffineTransform& before,
                                      const std::vector<Uuid>& skip) {
  const auto source = mask_settings_owner(document, mask).source;
  if (mask.follow != MaskFollow::source || !source || std::ranges::find(skip, *source) != skip.end() ||
      document.effective_lock(*source, LockScope::transform)) return std::nullopt;
  const auto after = document.world_matrix(mask.id);
  const auto undo = inverse(before);
  const auto source_world = document.world_matrix(*source);
  // Authored channels live inside the source's retained input and layout mapping.
  const auto input_world = transform_input_world_matrix(document, *source);
  const auto parent_inverse = input_world ? inverse(*input_world) : std::nullopt;
  const auto* old = document.transform_of(*source);
  if (!after || !undo || !source_world || !parent_inverse || !old || *after == before) return std::nullopt;
  const auto motion = compose(*after, *undo);
  const auto local = decompose(compose(*parent_inverse, compose(motion, *source_world)), old->origin);
  if (!local) return std::nullopt;
  auto* transform = document.mutable_transform(*source);
  if (!transform) return std::nullopt;
  transform->position = local->position;
  transform->rotation = local->rotation;
  transform->scale = local->scale;
  transform->affine = local->affine;
  return source;
}

bool MaskFamily::replace(MaskObjectIntent value) {
  auto* old = doc().mutable_find<MaskObjectIntent>(value.id);
  if (!old || old->parent != value.parent || old->children != value.children || !valid_mask_object(value))
    return false;
  if (value.link) {
    const auto* master = find(*value.link);
    if (!master || master->link) return false;
  }
  if (*old == value) return true;
  const auto before = doc().world_matrix(value.id);
  const bool moved = old->transform != value.transform;
  *old = std::move(value);
  doc().mark_changed({old->id}, false);
  if (moved && before) {
    const auto mask = *old;
    if (const auto source = carry_mask_source(doc(), mask, *before)) doc().mark_changed({*source}, false);
  }
  return true;
}

bool MaskFamily::copy_shared_animation_and_fx(const Uuid& master, const Uuid& link) {
  std::vector<AnimationTrack> copies;
  for (const auto& track : doc().base_animation_tracks())
    if (track.owner == master && mask_shared_property(track.property)) {
      auto copy = track;
      copy.id = make_uuid_v7();
      copy.owner = link;
      for (auto& key : copy.keys) key.id = make_uuid_v7();
      copies.push_back(std::move(copy));
    }
  if (!copies.empty()) {
    auto& tracks = doc().mutable_animation_tracks();
    tracks.insert(tracks.end(), std::make_move_iterator(copies.begin()),
                  std::make_move_iterator(copies.end()));
  }
  if (const auto* appearance = doc().appearance.appearance_of(master))
    for (const auto tag : std::vector<Uuid>(appearance->style_tags))
      if (doc().appearance.copy_style_tag(tag, link).empty()) return false;
  return true;
}

void MaskFamily::erase_references(const std::function<bool(const Uuid&)>& erased) {
  auto& store = doc().masks_;
  if (store.empty()) return;
  std::vector<MaskObjectIntent> masters;
  std::vector<std::pair<Uuid, Uuid>> detached_links;  // {master, surviving link}
  for (const auto& mask : std::as_const(store))
    if (mask.link && erased(*mask.link) && !erased(mask.id))
      if (const auto* master = find(*mask.link)) {
        if (std::ranges::find(masters, master->id, &MaskObjectIntent::id) == masters.end())
          masters.push_back(*master);
        detached_links.emplace_back(master->id, mask.id);
      }
  // Copy the master's animation and Mask FX while it still exists; the deletion cleanup
  // removes its tracks and appearance afterwards. A locked link cannot take the Mask FX.
  for (const auto& [master, link] : detached_links)
    (void)copy_shared_animation_and_fx(master, link);
  doc().erase_where(store, [&](const MaskObjectIntent& mask) { return erased(mask.id); });
  const bool stale = std::ranges::any_of(std::as_const(store), [&](const MaskObjectIntent& mask) {
    return (mask.link && erased(*mask.link)) || (mask.source && erased(*mask.source));
  });
  if (!stale) return;
  for (auto& mask : store) {
    if (mask.link && erased(*mask.link)) {
      const auto master = std::ranges::find(masters, *mask.link, &MaskObjectIntent::id);
      if (master != masters.end()) {
        mask.source = master->source;
        mask.mask.interpretation = master->mask.interpretation;
        mask.mattes = master->mattes;
        mask.mask.stage = master->mask.stage;
        mask.mask.invert = master->mask.invert;
        mask.mask.feather = master->mask.feather;
      }
      mask.link.reset();
    }
    if (mask.source && erased(*mask.source)) mask.source.reset();
  }
}

}  // namespace vecto::core
