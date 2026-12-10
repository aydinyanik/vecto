if (effect.type == EffectType::temporal_shift) {
  if (!effect.temporal_motion.empty()) input = united(input, transformed_bounds(effect.temporal_motion_bounds, matrix));
  for (const auto& sample : effect.temporal_samples)
    if (sample.source.item) input = united(input, transformed_bounds(sample.source.owner_bounds, matrix));
  return input;
}
