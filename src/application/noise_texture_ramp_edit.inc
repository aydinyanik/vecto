// Ramp topology is structural. Retained stop fields edit their active tracks,
// preserving base values and each selected owner's independent companion fields.
#include "effect_ramp_tools.inc"
bool prepare_effect_ramp_edit(Document& candidate, const Document& base_document,
    const Document& shown_document, const EffectSelection& primary, const EffectSelection& selection,
    bool auto_key, std::int32_t frame,
    AnimationInterpolation interpolation, EffectProperties& edit) {
  const auto target = [](const Document& doc, const EffectSelection& selection) {
    const auto address = effect_animation_property(selection.effect, "opacity");
    auto field = std::string_view(address);
    return effect_animation_target(doc, selection.definition, field);
  };
  const auto* first = target(shown_document, primary);
  const auto* shown = target(shown_document, selection);
  const auto* base = target(base_document, selection);
  const bool tools = edit.ramp_arrangement || edit.ramp_sampling || edit.ramp_sample_count;
  const bool contour=edit.contour_stops.has_value() || edit.contour_stop.has_value() ||
      (tools && base && base->type == EffectType::contour_lines);
  const auto type = contour ? EffectType::contour_lines : base && uses_effect_color_ramp(base->type) ? base->type : EffectType::noise;
  if (!first || !shown || !base || base->type!=type || first->type!=type || shown->type!=type) return false;
  const auto& displayed = contour?shown->contour.stops:shown->noise_texture.stops;
  const auto& source = tools ? displayed : contour?first->contour.stops:first->noise_texture.stops;
  const auto& authored = contour?base->contour.stops:base->noise_texture.stops;
  if(source.size()!=displayed.size()) return false;
  auto& stops_edit=contour?edit.contour_stops:edit.texture_stops;
  auto& stop_edit=contour?edit.contour_stop:edit.texture_stop;
  const bool replace_values=edit.ramp_sampling || edit.ramp_sample_count ||
      (contour?edit.contour_stops_replace_values:edit.texture_stops_replace_values);
  auto requested=stops_edit.value_or(source);
  std::vector<std::pair<Uuid, Uuid>> doubled;
  if (tools && (!prepare_effect_ramp_tools(*base, source, edit, requested, doubled) || stop_edit || stops_edit)) return false;
  const auto patch=stop_edit;
  if (patch) {
    if (stops_edit || patch->empty()) return false;
    const auto stop=std::ranges::find(requested,patch->stop,&GradientStop::id);
    if (stop==requested.end()) return false;
    patch->apply(*stop);
  }
  if (!valid_noise_texture_stops(requested)) return false;
  std::vector<GradientStop> result;
  std::vector<AnimationSample> keys;
  for (const auto& wanted : requested) {
    const auto original = std::ranges::find(source, wanted.id, &GradientStop::id);
    const bool added = original == source.end();
    const auto* visible = added ? nullptr : &displayed[std::size_t(original-source.begin())];
    auto stop = added ? wanted : *visible;
    if (added && !tools && selection != primary) stop.id = make_uuid_v7();
    const auto copy = std::ranges::find(doubled, wanted.id, &std::pair<Uuid, Uuid>::second);
    if (copy != doubled.end()) {
      const auto original_base = std::ranges::find(authored, copy->first, &GradientStop::id);
      if (original_base == authored.end()) return false;
      stop.color = original_base->color; stop.offset = .5 + .5 * original_base->offset;
      stop.interpolation = original_base->interpolation; stop.midpoint = original_base->midpoint;
      result.push_back(stop); continue; // Copy the complete motion below, not a sampled color.
    }
    const auto old = std::ranges::find(authored, stop.id, &GradientStop::id);
    const auto field = [&](auto& member, const auto& desired, const auto& observed,
                           const auto& base_value, std::string_view name) {
      const bool explicit_field=patch && patch->stop==wanted.id &&
          (name=="offset" ? patch->offset.has_value() : name=="color" ? patch->color.has_value()
           : name=="interpolation" ? patch->interpolation.has_value() : patch->midpoint.has_value());
      const bool changed = added || explicit_field || replace_values || desired != observed;
      member = changed ? desired : base_value;
      if (!changed) return;
      const auto property = effect_animation_property(selection.effect, noise_texture_stop_field(stop.id,name));
      const auto* track = candidate.find_container_animation_track(selection.definition,property);
      if (track ? track->enabled : auto_key) {
        AnimationValue key_value;
        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(desired)>, GradientStopInterpolation>)
          key_value = std::string(gradient_stop_interpolation_name(desired));
        else key_value = desired;
        keys.push_back({{},selection.definition,property,std::move(key_value)});
        member = base_value;
      }
    };
    field(stop.offset,wanted.offset,added ? wanted.offset : original->offset,
          old == authored.end() ? stop.offset : old->offset,"offset");
    field(stop.color,wanted.color,added ? wanted.color : original->color,
          old == authored.end() ? stop.color : old->color,"color");
    field(stop.interpolation,wanted.interpolation,added ? wanted.interpolation : original->interpolation,
          old == authored.end() ? stop.interpolation : old->interpolation,"interpolation");
    field(stop.midpoint,wanted.midpoint,added ? wanted.midpoint : original->midpoint,
          old == authored.end() ? stop.midpoint : old->midpoint,"midpoint");
    result.push_back(stop);
  }
  for (const auto& old : authored) if (std::ranges::find(result,old.id,&GradientStop::id) == result.end()) {
    const auto prefix = effect_animation_property(selection.effect,noise_texture_stop_field(old.id,{}));
    if (std::ranges::any_of(candidate.container_animation_tracks(),[&](const auto& track) {
      return track.owner == selection.definition && track.property.starts_with(prefix);
    })) return false;
  }
  stops_edit = result;
  stop_edit.reset();
  // Newly inserted IDs must be addressable before creating their keys.
  EffectProperties staged;(contour?staged.contour_stops:staged.texture_stops)=result;
  staged.ramp_sampling = edit.ramp_sampling;
  if (!candidate.effects.set_effect_properties({selection},staged) && !properties_match(candidate,{selection},staged)) return false;
  for (const auto& key : keys)
    if (!animation_component_editable(candidate,{key.owner,key.property}) ||
        !candidate.upsert_animation_key(key.owner,key.property,frame,key.value,interpolation)) return false;
  return copy_doubled_effect_tracks(candidate, base_document, selection, doubled);
}
