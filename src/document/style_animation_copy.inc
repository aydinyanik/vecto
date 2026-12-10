// Validated mutations publish copied intent and tracks; never append while iterating tracks.
void Document::clone_appearance_animation(const Uuid& owner, const Uuid& target,
    const std::unordered_map<std::string, Uuid>& ids, bool doubled_offsets, bool mapped_only,
    const Document* origin) {
  std::vector<AnimationTrack> copies;
  for (const auto& source : (origin ? *origin : *this).base_animation_tracks()) {
    if (source.owner != owner) continue;
    std::string property;
    bool remapped{};
    for (std::size_t begin = 0; begin < source.property.size();) {
      const auto end = source.property.find('.', begin);
      const auto token = source.property.substr(begin, end - begin);
      if (const auto found = ids.find(token); found != ids.end()) {
        property += found->second.text(); remapped = true;
      } else property += token;
      if (end == std::string::npos) break;
      property += '.'; begin = end + 1;
    }
    // Same-owner duplication copies only mapped components. A new definition
    // also inherits dormant/unknown addresses, without resurrecting components.
    if ((target == owner || mapped_only) && !remapped) continue;
    auto copy = source;
    copy.id = make_uuid_v7(); copy.owner = target; copy.property = std::move(property);
    for (auto& key : copy.keys) {
      key.id = make_uuid_v7();
      if (doubled_offsets && copy.value_type == AnimationValueType::number &&
          copy.property.ends_with(".offset")) {
        key.value = .5 + .5 * std::get<double>(key.value);
        key.tangents.incoming *= .5; key.tangents.outgoing *= .5;
        // Exact controls store relative value offsets, not absolute values.
        if (key.tangents.incoming_control) key.tangents.incoming_control->y *= .5;
        if (key.tangents.outgoing_control) key.tangents.outgoing_control->y *= .5;
      }
    }
    copies.push_back(std::move(copy));
  }
  if (copies.empty()) return;
  auto& tracks = mutable_animation_tracks();
  tracks.insert(tracks.end(), std::make_move_iterator(copies.begin()),
                std::make_move_iterator(copies.end()));
}

StyleDefinitionIntent Document::clone_style_definition(const StyleDefinitionIntent& source,
    const Document* origin, CopyIds* transfer_ids) {
  auto copy = source;
  std::unordered_map<std::string, Uuid> ids;
  const auto renew = [&](Uuid& id) {
    const auto next = make_uuid_v7(); ids.emplace(id.text(), next); id = next;
  };
  renew(copy.id);
  if (copy.audio_fx) for (auto& effect : copy.audio_fx->effects) {
    renew(effect.id);
    for (auto& layer : effect.fields) {
      renew(layer.id);
      for (auto& point : layer.remap) renew(point.id);
    }
    for (auto& layer : effect.fields) if (layer.parent_id) layer.parent_id = ids.at(layer.parent_id->text());
  }
  for (auto& entry : copy.entries) {
    renew(entry.id);
    for (auto& stop : entry.material.stops) renew(stop.id);
    for (auto& point : entry.material.freeform_points) renew(point.id);
    for (auto& point : entry.material.noise.remap) renew(point.id);
    for (auto& point : entry.stroke_width_profile) renew(point.id);
    for (auto& part : entry.dash_pattern) renew(part.id);
    if (entry.path_length_material) {
      for (auto& stop : entry.path_length_material->stops) renew(stop.id);
      for (auto& point : entry.path_length_material->noise.remap) renew(point.id);
    }
  }
  for (auto& effect : copy.effects) {
    renew(effect.id);
    for (auto& layer : effect.fields) {
      renew(layer.id);
      for (auto& point : layer.remap) renew(point.id);
    }
    for (auto& layer : effect.fields) if (layer.parent_id) layer.parent_id = ids.at(layer.parent_id->text());
    for (auto& point : effect.noise_deform_noise.remap) renew(point.id);
    for (auto& point : effect.organic_flow.noise.remap) renew(point.id);
    for (auto& point : effect.organic_flow.source_remap) renew(point.id);
    for (auto& point : effect.noise_texture.noise.remap) renew(point.id);
    for (auto& stop : effect.noise_texture.stops) renew(stop.id);
    for (auto& stop : effect.contour.stops) renew(stop.id);
    for (auto& point : effect.contour.remap) renew(point.id);
    for (auto& point : effect.surface_map.response) renew(point.id);
    if (effect.type == EffectType::spectral_refraction) for (auto& light : effect.spectral_refraction.lights) renew(light.id);
    for (auto& point : effect.transition_noise.remap) renew(point.id);
    for (auto& profile : effect.echo_profiles)
      for (auto& point : profile) renew(point.id);
    for (auto& profile : effect.bevel_profiles)
      for (auto& point : profile) renew(point.id);
    for (auto& channel : effect.curves.channels)
      for (auto& point : channel) renew(point.id);
    for (auto& channel : effect.hsv.curves)
      for (auto& point : channel) renew(point.id);
    for (auto& point : effect.auto_gain.remap) renew(point.id);
    for (auto& point : effect.swirl.remap) renew(point.id);
    for (auto& point : effect.light_wrap.falloff) renew(point.id);
    for (auto& point : effect.distance.falloff) renew(point.id);
    for (auto& point : effect.morphology.profile) renew(point.id);
    renew_lens_flare_ids(effect, [&](Uuid& value) { renew(value); });
  }
  if (transfer_ids) transfer_ids->insert(ids.begin(), ids.end());
  clone_appearance_animation(source.id, copy.id, ids, false, false, origin);
  for (auto& effect : copy.effects) {
    if (effect.type == EffectType::fx_graph) remap_fx_graph(effect.graph.write(), effect.id, [&](const Uuid& id) -> const Uuid* {
      const auto found = ids.find(id.text());
      return found == ids.end() ? nullptr : &found->second;
    });
    if (effect.group) effect.group = ids.at(effect.group->text());
    if (effect.mask_target) if (const auto found = ids.find(effect.mask_target->text()); found != ids.end()) effect.mask_target = found->second;
  }
  return copy;
}
