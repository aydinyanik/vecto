void bound_effect_list(std::vector<EffectEntry>& effects);

// Sampled FX of Style definition `owner`, or of the FX nodes in object `owner`'s graphs.
void bound_animated_levels(Document& doc, const Uuid& owner) {
  if (doc.appearance.find_style_definition(owner)) {
    if (auto* definition = doc.mutable_find<StyleDefinitionIntent>(owner)) bound_effect_list(definition->effects);
    return;
  }
  // The FX nodes of an object's graphs, or of the nodes inside Node Group definition `owner`.
  const auto with_effects = [](const NodeGraphTag& graph) { return !graph_effects(graph).empty(); };
  if (std::ranges::none_of(graph_scopes(doc, owner), with_effects)) return;
  for (auto& graph : mutable_graph_scopes(doc, owner))
    if (with_effects(graph)) bound_effect_list(graph.effects.write());
}

void bound_effect_list(std::vector<EffectEntry>& effects) {
  for (auto& effect : effects) {
    if(effect.type==EffectType::noise) normalize_sampled_noise(effect.noise_texture.noise);
    if(effect.type==EffectType::noise_deform) normalize_sampled_noise(effect.noise_deform_noise);
    if(effect.type==EffectType::organic_flow) {
      normalize_sampled_noise(effect.organic_flow.noise);
      bound_sampled_profile(effect.organic_flow.source_remap);
    }
    if(effect.type==EffectType::transition) normalize_sampled_noise(effect.transition_noise);
    if(effect.type==EffectType::curves)
      for(auto& channel:effect.curves.channels) bound_sampled_profile(channel);
    if(effect.type==EffectType::hsv_curves)
      for(std::size_t i=0;i<effect.hsv.curves.size();++i) {
        auto& channel=effect.hsv.curves[i]; bound_sampled_profile(channel,-1.,1.);
        if(i<3) normalize_hsv_seam(channel);
      }
    if(effect.type==EffectType::bevel_emboss)
      for(auto& profile:effect.bevel_profiles) bound_sampled_profile(profile);
    if(effect.type==EffectType::contour_lines) bound_sampled_profile(effect.contour.remap);
    if(effect.type==EffectType::auto_gain) bound_sampled_profile(effect.auto_gain.remap);
    if(effect.type==EffectType::swirl) bound_sampled_profile(effect.swirl.remap);
    if(effect.type==EffectType::light_wrap) bound_sampled_profile(effect.light_wrap.falloff);
    if(effect.type==EffectType::distance) bound_sampled_profile(effect.distance.falloff);
    if(effect.type==EffectType::erode_dilate) bound_sampled_profile(effect.morphology.profile);
    if(effect.type==EffectType::lens_flare)
      for(auto& element:effect.lens_flare.elements)
        for(const auto& curve:lens_flare_curves()) bound_sampled_profile(element.*curve.member);
    if(effect.type==EffectType::surface_map) bound_sampled_profile(effect.surface_map.response);
    if(effect.type==EffectType::echo)
      for(std::size_t channel=0;channel<effect.echo_profiles.size();++channel)
        bound_sampled_profile(effect.echo_profiles[channel],channel==1 ? -180.0 : 0.0,
            channel==1 ? 180.0 : channel==2 ? 2.0 : 1.0);
    if (effect.type!=EffectType::levels) continue;
    for (auto& channel : effect.levels.channels) {
      if (channel.input_black<channel.input_white) continue;
      channel.input_white=std::max(channel.input_white,1.0e-6);
      channel.input_black=std::min(channel.input_black,std::nextafter(channel.input_white,0.));
    }
  }
}
