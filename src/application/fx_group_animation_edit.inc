// Component-addressed effects restore only the source properties being keyed.
bool stage_effect_component_key(Document& candidate, const Document& original,
                        const EffectSelection& selection, std::string_view field,
                        bool auto_key, double frame, AnimationInterpolation interpolation,
                        bool& handled) {
  const auto* entries = original.effects.effect_entries(selection.definition, selection.effect);
  const auto effect = entries ? std::ranges::find(*entries, selection.effect, &EffectEntry::id)
                              : std::vector<EffectEntry>::const_iterator{};
  if (!entries || effect == entries->end()) return false;
  const auto property = effect_animation_property(selection.effect, field);
  handled = true;
  const auto* track = original.find_base_animation_track(selection.definition, property);
  if ((track && !track->enabled) || (!track && !auto_key)) return true;
  const auto value = animation_base_value(candidate, selection.definition, property);
  const auto type = animatable_property_type(candidate, selection.definition, property);
  if (!value || !type || !candidate.upsert_animation_key(selection.definition, property, frame,
      *value, continuous_animation_type(*type) ? interpolation : AnimationInterpolation::step)) return false;
  // Graph-owned FX live in the owner's graph, not a Style definition (CORE-045).
  auto* staged_entries = candidate.effects.mutable_effect_entries(selection.definition);
  if (!staged_entries) staged_entries = mutable_effect_list_of(candidate, selection.definition, selection.effect);
  if (!staged_entries) return false;
  const auto staged = std::ranges::find(*staged_entries, selection.effect, &EffectEntry::id);
  if (staged == staged_entries->end()) return false;
  auto& restored = *staged;
  // Every typed FX field uses the same source restoration, including ordinary
  // numeric, mode and Boolean controls. The candidate already carries the edit's
  // invalidation; retain unkeyed companions while restoring only the keyed member.
#define FIELD(ID, MEMBER, EDIT, ELIGIBLE, LOW, HIGH) \
  if (field == ID) { restored.MEMBER = effect->MEMBER; return true; }
#include "vecto/core/effect_animation_fields.inc"
#undef FIELD
  if (effect->type == EffectType::lens_flare && lens_flare_element_image_field(field)) {
    // A Textured element's image reference (LF-5) restores only that reference.
    const auto address = parse_lens_flare_element_field(field);
    const auto& from = effect->lens_flare.elements;
    auto& to = restored.lens_flare.elements;
    const auto source = std::ranges::find(from, address->element, &LensFlareElement::id);
    const auto target = std::ranges::find(to, address->element, &LensFlareElement::id);
    if (source == from.end() || target == to.end()) return false;
    target->image = source->image;
    return true;
  }
  if (effect->type == EffectType::lens_flare && is_lens_flare_component_field(field) &&
      (field.ends_with(".midpoint") || field.ends_with(".interpolation"))) {
    // A ramp stop's shape channel restores only that stop member (CORE-033).
    for (const auto& element : effect->lens_flare.elements) {
      for (const auto& stop : element.ramp) {
        const bool midpoint = field == lens_flare_ramp_stop_field(element.id, stop.id, "midpoint");
        if (!midpoint && field != lens_flare_ramp_stop_field(element.id, stop.id, "interpolation")) continue;
        auto& elements = restored.lens_flare.elements;
        const auto target = std::ranges::find(elements, element.id, &LensFlareElement::id);
        if (target == elements.end()) return false;
        const auto target_stop = std::ranges::find(target->ramp, stop.id, &GradientStop::id);
        if (target_stop == target->ramp.end()) return false;
        if (midpoint) target_stop->midpoint = stop.midpoint;
        else target_stop->interpolation = stop.interpolation;
        return true;
      }
    }
    return false;
  }
  if (effect->type == EffectType::lens_flare && is_lens_flare_component_field(field)) {
    // An element or group channel (by ID) restores only that member.
    bool copied = false;
    (void)visit_lens_flare_element_field(effect->lens_flare, field, [&](const auto& source, double, double) {
      (void)visit_lens_flare_element_field(restored.lens_flare, field, [&](auto& target, double, double) {
        if constexpr (std::is_same_v<std::decay_t<decltype(source)>, std::decay_t<decltype(target)>>) {
          target = source;
          copied = true;
        }
        return true;
      });
      return true;
    });
    return copied;
  }
  if (effect->type == EffectType::neighborhood_filter) {
    for (std::size_t i = 0; i < kNeighborhoodCells; ++i) {
      if (field == neighborhood_cell_field(i)) {
        restored.neighborhood.weights[i] = effect->neighborhood.weights[i]; return true;
      }
      if (field == neighborhood_cell_field(i, true)) {
        restored.neighborhood.enabled[i] = effect->neighborhood.enabled[i]; return true;
      }
    }
  }
  return false;
}
