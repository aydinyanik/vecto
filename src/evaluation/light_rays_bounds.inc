  if(effect.type==EffectType::light_rays) {
    const auto to_owner=inverse(matrix);if(!to_owner) return input;
    double reach=effect.projected_length,softness=effect.blur_radius;
    for(const auto& map:effect.parameter_maps) {
      if(map.property=="projected_length") reach=map.support;
      if(map.property=="blur_radius") softness=map.support;
    }
    const auto source=effect.projected_source_bounds.empty()?transformed_bounds(input,*to_owner):effect.projected_source_bounds;
    return united(input,transformed_bounds(light_ray_bounds(effect,source,reach,softness),matrix));
  }
