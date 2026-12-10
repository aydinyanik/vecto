bool valid_chromatic_aberration(const EffectEntry& value) noexcept {
  return std::isfinite(value.chromatic_aberration_distance) &&
      value.chromatic_aberration_distance >= 0.0 && value.chromatic_aberration_distance <= 1.0e6 &&
      std::isfinite(value.chromatic_aberration_angle) &&
      value.chromatic_aberration_angle >= -180.0 && value.chromatic_aberration_angle <= 180.0 &&
      !chromatic_aberration_channels_name(value.chromatic_aberration_channels).empty() &&
      is_public_blend_mode(value.chromatic_aberration_first_blend) &&
      is_public_blend_mode(value.chromatic_aberration_second_blend);
}

bool has_chromatic_edit(const EffectProperties& p) noexcept {
  return p.chromatic_aberration_distance || p.chromatic_aberration_angle ||
      p.chromatic_aberration_channels || p.chromatic_aberration_first_blend ||
      p.chromatic_aberration_second_blend || p.chromatic_aberration_background_aware;
}

void apply_chromatic_edit(EffectEntry& value, const EffectProperties& p) noexcept {
  if (p.chromatic_aberration_distance) value.chromatic_aberration_distance = *p.chromatic_aberration_distance;
  if (p.chromatic_aberration_angle) value.chromatic_aberration_angle = *p.chromatic_aberration_angle;
  if (p.chromatic_aberration_channels) value.chromatic_aberration_channels = *p.chromatic_aberration_channels;
  if (p.chromatic_aberration_first_blend) value.chromatic_aberration_first_blend = *p.chromatic_aberration_first_blend;
  if (p.chromatic_aberration_second_blend) value.chromatic_aberration_second_blend = *p.chromatic_aberration_second_blend;
  if (p.chromatic_aberration_background_aware) value.chromatic_aberration_background_aware = *p.chromatic_aberration_background_aware;
}
