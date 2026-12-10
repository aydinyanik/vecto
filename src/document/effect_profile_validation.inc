// Included in effect_document.cpp's anonymous namespace.
bool valid_curve(const std::vector<SplineProfilePoint>& curve) noexcept {
  if (curve.size() < 2 || curve.size() > 64 || curve.front().position != 0.0 ||
      curve.back().position != 1.0) return false;
  for (std::size_t index = 0; index < curve.size(); ++index) {
    const auto& point = curve[index];
    const double previous = index == 0 ? 0.0 : curve[index - 1].position;
    const double next = index + 1 == curve.size() ? 1.0 : curve[index + 1].position;
    if (!is_uuid_v7(point.id.text()) || !is_finite(point.position) ||
        !is_finite(point.value) || (index > 0 && point.position <= previous) ||
        point.position < 0.0 || point.position > 1.0 || point.value < 0.0 ||
        point.value > 1.0 || !is_finite(point.in_handle.x) ||
        !is_finite(point.in_handle.y) || !is_finite(point.out_handle.x) ||
        !is_finite(point.out_handle.y) || point.in_handle.x > 0.0 ||
        point.out_handle.x < 0.0 ||
        point.position + point.in_handle.x < previous ||
        point.position + point.out_handle.x > next ||
        point.value + point.in_handle.y < 0.0 ||
        point.value + point.in_handle.y > 1.0 ||
        point.value + point.out_handle.y < 0.0 ||
        point.value + point.out_handle.y > 1.0) return false;
  }
  return true;
}

bool valid_levels(const EffectLevelsSettings& levels) noexcept {
  return std::ranges::all_of(levels.channels, [](const EffectLevelsChannel& channel) {
    return is_finite(channel.input_black) && is_finite(channel.input_white) &&
        is_finite(channel.gamma) && is_finite(channel.output_black) &&
        is_finite(channel.output_white) && channel.input_black >= 0.0 &&
        channel.input_black < channel.input_white && channel.input_white <= 1.0 &&
        channel.gamma >= 0.01 && channel.gamma <= 10.0 &&
        channel.output_black >= 0.0 && channel.output_black <= 1.0 &&
        channel.output_white >= 0.0 && channel.output_white <= 1.0;
  });
}
