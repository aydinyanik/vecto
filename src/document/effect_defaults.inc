EffectEntry default_effect(EffectType type) {
  EffectEntry effect; if (type == EffectType::spectral_refraction) effect.spectral_refraction = SpectralRefractionSettings{};
  effect.id = make_uuid_v7();
  effect.type = type;
  effect.type_discriminator = std::string(effect_type_name(type));
  effect.blend_mode = default_effect_blend_mode(type);
  effect.shadow_color = default_effect_shadow_color(type);
  // An FX Graph's `mask` holds its Output's Mask input, which by default mixes the graph's
  // result back to its input (docs/features/fx-graph.md, section 14).
  if (type == EffectType::fx_graph) effect.mask.placement = MaskPlacement::contribution;
  // A Repeat zone starts with four passes, keeping the last.
  if (type == EffectType::fx_repeat) effect.repeat = RepeatIntent{.iterations = 4, .output = RepeatOutput::last};
  if (is_radiance_effect(type)) {
    effect.blur_radius = type == EffectType::bloom ? 32.0 : type == EffectType::streaks ? 100.0 : 12.0;
    if (type == EffectType::exponential_glow || type == EffectType::halation) effect.light_color_mode = LightColorMode::solid;
    effect.shadow_offset = {};
    effect.shadow_opacity = 1.0;
    if(type==EffectType::light_rays) {
      effect.blur_radius=2;effect.light_color_mode=LightColorMode::solid;
      effect.projected_light_x=0;effect.projected_light_y=0;effect.projected_length=400;
      effect.projected_perspective=true;effect.projected_spread_angle=2;effect.projected_fade=1;
      effect.noise_texture.stops=default_gradient_stops({255,100,24,255});
    }
  } else if (type == EffectType::projected_shadow) {
    effect.blur_radius = 0.0;
    effect.shadow_offset = {};
  } else if (type == EffectType::drop_shadow || type == EffectType::inner_shadow) {
    effect.blur_radius = 16.0;
  } else if (type == EffectType::outer_glow || type == EffectType::inner_glow) {
    effect.blur_radius = 16.0;
    effect.shadow_offset = {};
    effect.shadow_opacity = 0.75;
  } else if (type == EffectType::surface_map) {
    effect.surface_map.response=default_surface_response();
  } else if (type == EffectType::organic_flow) {
    effect.organic_flow.source_remap=identity_curve();
  } else if (type == EffectType::contour_lines) {
    effect.contour.remap=identity_curve();
    effect.contour.stops=default_gradient_stops({0,0,0,255});
  } else if (type == EffectType::bevel_emboss) {
    for (auto& profile : effect.bevel_profiles) profile = identity_curve();
  } else if (type == EffectType::curves) {
    for (auto& channel : effect.curves.channels) channel = identity_curve();
  } else if (type == EffectType::hsv_curves) {
    for (std::size_t channel = 0; channel < effect.hsv.curves.size(); ++channel)
      effect.hsv.curves[channel] = default_hsv_curve(channel);
  } else if (type == EffectType::auto_gain) {
    effect.auto_gain.remap = identity_curve();
  } else if (type == EffectType::swirl) {
    effect.swirl.remap = default_swirl_remap();
  } else if (type == EffectType::light_wrap) {
    effect.light_wrap.falloff = default_light_wrap_falloff();
  } else if (type == EffectType::distance) {
    effect.distance.falloff = default_distance_falloff();
  } else if (type == EffectType::erode_dilate) {
    effect.morphology.profile = default_morphology_profile();
  } else if (type == EffectType::lens_flare) {
    effect.lens_flare = default_lens_flare();
  } else if (type == EffectType::echo) {
    effect.echo_profiles[0] = {{make_uuid_v7(), 0, 1, {}, {1.0/3, -1.0/3}},
                               {make_uuid_v7(), 1, 0, {-1.0/3, 1.0/3}, {}}};
    for (std::size_t i = 1; i < 3; ++i) {
      const double value = i == 2 ? 1.0 : 0.0;
      effect.echo_profiles[i] = {{make_uuid_v7(), 0, value, {}, {1.0/3, 0}},
                                 {make_uuid_v7(), 1, value, {-1.0/3, 0}, {}}};
    }
  } else if (type == EffectType::film_grain) {
    effect.film_grain_seed = effect_seed(effect.id);
  } else if (type == EffectType::noise) {
    effect.noise_texture.stops = default_gradient_stops({0, 0, 0, 255});
  } else if (type == EffectType::gradient_map || type == EffectType::stroke) {
    effect.noise_texture.stops = default_gradient_map_stops();
  } else if (type == EffectType::lenia) {
    effect.noise_texture.stops = default_lenia_stops();
  } else if (type == EffectType::fx_graph) {
    effect.group_name = "FX Graph";
    // The graph's Output is the result; Object Original stays available inside the graph.
    effect.group_composition = EffectGroupComposition::replace;
    effect.graph = default_fx_graph(effect.id);
  }
  return effect;
}
