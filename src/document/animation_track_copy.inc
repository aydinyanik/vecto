bool Document::paste_animation_track(const AnimationTrack& source,
                                    const AnimationPropertyAddress& target,
                                    std::optional<double> key_offset,
                                    std::vector<TrackKeyRef>* pasted_keys,
                                    bool check_rendering_colors) {
  auto address = target;
  address.property = canonical_color_animation_property(*this, address.owner, std::move(address.property));
  if (animatable_property_type(*this, address.owner, address.property) != source.value_type ||
      !animation_component_editable(*this, address)) return false;
  // Copy before detaching: source may itself be a track in this document.
  auto copy = source;
  if (key_offset) for (auto& key : copy.keys) key.frame += *key_offset;
  Document validation = *this;
  for (const auto& key : copy.keys)
    if (!valid_frame(key.frame) || !valid_interpolation(key.interpolation) ||
        !finite_animation_value(key.value) || !value_matches(source.value_type, key.value) ||
        !valid_color_component_key(address.property, key.value) ||
        !apply_sample(validation, {{}, address.owner, address.property, key.value})) return false;
  copy.id = make_uuid_v7(); copy.owner = address.owner; copy.property = address.property;
  for (auto& key : copy.keys) {
    key.id = make_uuid_v7();
    if (animation_property_requires_step(copy.property) || (discrete(copy.value_type) && !animation_property_tweens_integers(copy.property)))
      key.interpolation = AnimationInterpolation::step;
    if(animation_property_requires_step(copy.property)) {key.procedure.reset();key.departure_procedure.reset();key.tangents={};}
  }
  if (key_offset) {
    if (const auto* destination = find_base_animation_track(address.owner, address.property)) {
      auto merged = *destination;
      for (const auto& key : copy.keys) {
        std::erase_if(merged.keys, [&](const auto& old) { return old.frame == key.frame; });
        merged.keys.push_back(key);
      }
      std::ranges::sort(merged.keys, {}, &AnimationKey::frame);
      copy = std::move(merged);
    }
  }
  Document candidate = *this;
  if (address.property.starts_with("text.range.")) {
    auto* text = candidate.mutable_find<TextIntent>(address.owner);
    if (!text || !capture_text_property_range(*text, address.property)) return false;
  }
  if (!selected_layer_channel_refusal(candidate, address.owner, address.property).empty()) return false;
  // A layer stores the pasted values as they are, relative to the channel's reference.
  std::optional<Uuid> layer_id;
  if (const auto* layer = candidate.animation_layer_record_target(address.owner, address.property)) {
    layer_id = layer->id;
    const auto has_reference = std::ranges::any_of(layer->references, [&](const AnimationLayerReference& entry) {
      return entry.owner == address.owner && entry.property == address.property;
    });
    if (!has_reference) {
      const auto reference = composed_channel_value(candidate, address.owner, address.property,
                                                    copy.keys.empty() ? 0.0 : copy.keys.front().frame);
      if (!reference) return false;
      auto& layers = candidate.mutable_animation_layers();
      std::ranges::find(layers, *layer_id, &AnimationLayer::id)->references.push_back(
          {address.owner, address.property, *reference});
    }
  }
  auto& tracks = layer_id
      ? std::ranges::find(candidate.mutable_animation_layers(), *layer_id, &AnimationLayer::id)->tracks
      : candidate.mutable_animation_tracks();
  std::erase_if(tracks, [&](const auto& track) {
    return track.owner == address.owner && track.property == address.property;
  });
  // Do not replay interactive profile setters: those intentionally prohibit
  // dormant final-key profiles and connection edits without two active sides.
  tracks.push_back(copy);
  if (!candidate.finite() ||
      (check_rendering_colors && !rendering_colors_fit(candidate, address.owner, copy.property))) return false;
  candidate.mark_animation_changed(animation_affected_owners(candidate, address.owner),
                                   bool(tracking_channel_of_address(address.property)));
  if (pasted_keys) for (const auto& key : copy.keys) {
    if (!key_offset || std::ranges::any_of(source.keys, [&](const auto& original) {
          return original.frame + *key_offset == key.frame;
        })) pasted_keys->push_back({copy.id, key.id});
  }
  *this = std::move(candidate);
  return true;
}
