// Map endpoints by role and interiors by authored ordinal. Reuse per-owner
// staging; never replace unmatched points or bake sampled companion values.
const EffectEntry* curve_edit_source(const Document& document, const EffectProperties& properties) {
  if (!properties.curve_channel || properties.curve_channel->reset_to_identity) return nullptr;
  const auto located = locate_effect(document, properties.curve_channel->source_effect);
  if (!located) return nullptr;
  const auto address = effect_animation_property(located->effect, {});
  auto field = std::string_view(address);
  const auto* source = effect_animation_target(document, located->definition, field);
  return source && source->type == EffectType::curves ? source : nullptr;
}

bool curve_endpoint_correspondence(const Document& document,
    const std::vector<EffectSelection>& targets, const EffectProperties& properties) {
  const auto* source = curve_edit_source(document, properties);
  if (!source) return false;
  const auto channel = static_cast<std::size_t>(properties.curve_channel->channel);
  if (channel >= source->curves.channels.size()) return false;
  return std::ranges::any_of(targets, [&](const auto& target) {
    const auto address = effect_animation_property(target.effect, {});
    auto field = std::string_view(address);
    const auto* effect = effect_animation_target(document, target.definition, field);
    return effect && effect->type == EffectType::curves &&
        effect->curves.channels[channel].size() != source->curves.channels[channel].size();
  });
}

bool prepare_curve_endpoint_edit(const Document& displayed,
    const std::vector<EffectSelection>& targets, const EffectSelection& target, EffectProperties& properties) {
  const auto* source = curve_edit_source(displayed, properties);
  if (!source || !std::ranges::any_of(targets, [&](const auto& entry) { return entry.effect == source->id; })) return false;
  auto& patch = *properties.curve_channel;
  const auto channel = static_cast<std::size_t>(patch.channel);
  const auto& shown = source->curves.channels[channel];
  if (patch.points.size() != shown.size() || shown.size() < 2) return false;
  auto probe = *source;
  probe.curves.channels[channel] = patch.points;
  if (!valid_effect_entry(probe)) return false;
  const auto address = effect_animation_property(target.effect, {});
  auto field = std::string_view(address);
  const auto* effect = effect_animation_target(displayed, target.definition, field);
  if (!effect || effect->type != EffectType::curves) return false;
  auto points = corresponding_profile_edit(shown, effect->curves.channels[channel],
      patch.points, target.effect == source->id, false, true);
  if (!points) return false;
  if (patch.coordinate) {
    const auto found = std::ranges::find(shown, patch.coordinate->point, &SplineProfilePoint::id);
    if (found == shown.end()) return false;
    const auto index = std::size_t(found - shown.begin());
    const auto mapped = corresponding_profile_index(index, shown.size(), points->size());
    if (!mapped || !profile_animation_field_used(patch.coordinate->input ? "position" : "value", index, shown.size())) return false;
    // Numeric commits are explicit even if equal to the primary displayed value.
    if (patch.coordinate->input) (*points)[*mapped].position = patch.points[index].position;
    else (*points)[*mapped].value = patch.points[index].value;
    patch.coordinate->point = (*points)[*mapped].id;
  }
  patch.source_effect = target.effect;
  patch.points = std::move(*points);
  return true;
}
