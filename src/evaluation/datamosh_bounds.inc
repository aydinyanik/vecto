// Datamosh changes RGB only; its coverage and bounds are exactly its input's.
if (effect.type == EffectType::datamosh) return input;
if (effect.type == EffectType::organic_flow) {
  double amount=effect.organic_flow.flow;
  for (const auto& map:effect.parameter_maps)
    if (map.property=="organic_flow.flow") amount=std::max(amount,map.support);
  const auto space=effect.noise_object_mapping ? inverse(*effect.noise_object_mapping).value_or(matrix) : matrix;
  const double x=(std::abs(space.a)+std::abs(space.c))*amount;
  const double y=(std::abs(space.b)+std::abs(space.d))*amount;
  return {input.x-x,input.y-y,input.width+2*x,input.height+2*y};
}
if (effect.type == EffectType::ink_bleed) {
  // Gravity and Flow bias travel by up to 0.85: the front reaches 1/(1-bias) times Reach.
  double amount=effect.ink_bleed.reach;
  for (const auto& map:effect.parameter_maps)
    if (map.property=="ink_bleed.reach") amount=std::max(amount,map.support);
  amount/=1-std::min(.85,.75*std::clamp(effect.ink_bleed.gravity,0.,1.)+.5*std::clamp(effect.ink_bleed.flow,0.,1.));
  const auto space=effect.noise_object_mapping ? inverse(*effect.noise_object_mapping).value_or(matrix) : matrix;
  const double x=(std::abs(space.a)+std::abs(space.c))*amount;
  const double y=(std::abs(space.b)+std::abs(space.d))*amount;
  // Stains persist wherever the source has been: carry the input along the source's
  // world path. `matrix` maps owner-local units into the input's space.
  Rect swept=input;
  if (effect.datamosh_path)
    if (const auto to_owner=inverse(effect.datamosh_world))
      if (const auto from_input=inverse(matrix)) {
        const auto to_input=compose(matrix,*to_owner),to_world=compose(effect.datamosh_world,*from_input);
        for (const auto& moved:*effect.datamosh_path)
          swept=united(swept,transformed_bounds(input,compose(to_input,compose(moved,to_world))));
      }
  return {swept.x-x,swept.y-y,swept.width+2*x,swept.height+2*y};
}
