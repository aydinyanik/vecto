namespace {
Rect morphology_effect_bounds(Rect input, const EvaluatedEffect& effect, AffineTransform matrix) {
  double support = std::max(0., effect.morphology.distance);
  // A rotated footprint reaches past the axis-aligned square of radius Distance.
  bool aspect = effect.morphology.aspect != 0;
  for (const auto& map : effect.parameter_maps) aspect = aspect || map.property == "morphology.aspect";
  const double period = morphology_footprint_period(effect.morphology.neighborhood, aspect);
  bool rotated = period > 0 && std::fmod(effect.morphology.angle, period) != 0;
  for (const auto& map : effect.parameter_maps) {
    if (map.property == "morphology.distance") support = map.support;
    if (map.property == "morphology.angle" && map.pixels && period > 0) rotated = true;
  }
  if (rotated) support *= morphology_neighborhood_reach(effect.morphology.neighborhood);
  // Fringe lengthens one channel's spread; Falloff's ring smoothing (sigma at most a
  // quarter of the radius) blurs light up to three quarters of it past the footprint.
  double fringe = std::abs(effect.morphology.fringe);
  bool falloff = effect.morphology.falloff > 0;
  for (const auto& map : effect.parameter_maps) {
    if (map.property == "morphology.fringe")
      fringe = map.pixels ? std::max(std::abs(map.minimum), std::abs(map.maximum)) : 50.;
    if (map.property == "morphology.falloff") falloff = true;
  }
  support *= (1+fringe/100)*(falloff ? 1.75 : 1.);
  const double x = support * (std::abs(matrix.a) + std::abs(matrix.c));
  const double y = support * (std::abs(matrix.b) + std::abs(matrix.d));
  return {input.x-x, input.y-y, input.width+2*x, input.height+2*y};
}
} // namespace
