bool stage_field_layer_animation(Document& candidate, const Document& source,
    const Document& displayed, const Uuid& owner, bool auto_key, std::int32_t frame,
    AnimationInterpolation interpolation) {
  auto* layers = mutable_field_layers(candidate, owner);
  if (!layers) return false;
  const auto address = field_layer_address(candidate, owner, "field.layer.");
  std::vector<Uuid> removed_tracks;
  for (const auto& track : source.container_animation_tracks()) {
    if (track.owner != address.owner || !track.property.starts_with(address.property)) continue;
    if (!field_layer_for_property(candidate, address.owner, track.property)) removed_tracks.push_back(track.id);
    else if (!animation_base_value(candidate, address.owner, track.property)) return false;
  }
  for (const auto& id : removed_tracks) if (!candidate.delete_animation_track(id)) return false;
  std::vector<AnimationSample> keys;
  for (auto& layer : *layers) {
    for (const auto& local_property : field_layer_properties(layer)) {
      const auto property = field_layer_address(candidate, owner, local_property).property;
      const auto base = animation_base_value(source, address.owner, property);
      const auto shown = animation_base_value(displayed, address.owner, property);
      const auto requested = animation_base_value(candidate, address.owner, property);
      if (!base || !shown || !requested) continue;
      const bool changed = *requested != *shown;
      const auto* track = candidate.find_container_animation_track(address.owner, property);
      const bool key = changed && (track ? track->enabled : auto_key);
      if (changed && !animation_component_editable(candidate, {address.owner, property})) return false;
      if (!changed || key) visit_field_layer_property(layer, property, [&](auto& member) {
        using T = std::remove_cvref_t<decltype(member)>;
        if constexpr (std::is_enum_v<T>) member = static_cast<T>(std::get<std::int64_t>(*base));
        else member = std::get<T>(*base);
        return true;
      });
      if (key) keys.push_back({{}, address.owner, property, *requested});
    }
  }
  for (const auto& key : keys)
    if (!candidate.upsert_animation_key(key.owner, key.property, frame, key.value,
        (std::holds_alternative<double>(key.value) || std::holds_alternative<Color>(key.value))
            ? interpolation : AnimationInterpolation::step)) return false;
  return true;
}
