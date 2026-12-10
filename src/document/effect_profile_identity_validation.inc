if (effect.type == EffectType::echo) for (const auto& profile : effect.echo_profiles) if (!validate_profile_ids(profile)) return false;
if (effect.type == EffectType::bevel_emboss) for (const auto& profile : effect.bevel_profiles) if (!validate_profile_ids(profile)) return false;
if (effect.type == EffectType::spectral_refraction)
  for (const auto& light : effect.spectral_refraction.lights)
    if (!identities.insert(light.id).second) return false;
if (effect.type == EffectType::lens_flare)
  for (const auto& element : effect.lens_flare.elements) {
    if (!identities.insert(element.id).second) return false;
    for (const auto& ramp_stop : element.ramp)
      if (!identities.insert(ramp_stop.id).second) return false;
    for (const auto& curve : lens_flare_curves())
      for (const auto& point : element.*curve.member)
        if (!identities.insert(point.id).second) return false;
  }
if (effect.type == EffectType::contour_lines) {
  if (!validate_profile_ids(effect.contour.remap)) return false;
  for (const auto& contour_stop : effect.contour.stops)
    if (!identities.insert(contour_stop.id).second) return false;
}
if (effect.type == EffectType::surface_map && !validate_profile_ids(effect.surface_map.response)) return false;
if (effect.type == EffectType::transition && !validate_profile_ids(effect.transition_noise.remap)) return false;
if (effect.type == EffectType::curves)
  for (const auto& channel : effect.curves.channels)
    if (!validate_profile_ids(channel)) return false;
if (effect.type == EffectType::hsv_curves)
  for (const auto& profile : effect.hsv.curves)
    if (!validate_profile_ids(profile)) return false;
if (effect.type == EffectType::auto_gain && !validate_profile_ids(effect.auto_gain.remap)) return false;
if (effect.type == EffectType::swirl && !validate_profile_ids(effect.swirl.remap)) return false;
if (effect.type == EffectType::light_wrap && !validate_profile_ids(effect.light_wrap.falloff)) return false;
if (effect.type == EffectType::distance && !validate_profile_ids(effect.distance.falloff)) return false;
if (effect.type == EffectType::erode_dilate && !validate_profile_ids(effect.morphology.profile)) return false;
