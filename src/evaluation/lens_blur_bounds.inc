Rect lens_blur_bounds(Rect input, const EvaluatedEffect& effect, AffineTransform matrix) noexcept {
  double radius = effect.blur_radius;
  for (const auto& map : effect.parameter_maps) if (map.property == "blur_radius") radius = map.support;
  radius = std::clamp(radius, 0., 10000.);
  const double angle = effect.lens.rotation * std::numbers::pi / 180.;
  const double c = std::cos(angle), s = std::sin(angle);
  const double x = radius * (std::abs(matrix.a*c + matrix.c*s) * effect.lens.aspect +
                             std::abs(matrix.c*c - matrix.a*s));
  const double y = radius * (std::abs(matrix.b*c + matrix.d*s) * effect.lens.aspect +
                             std::abs(matrix.d*c - matrix.b*s));
  return {input.x-x, input.y-y, input.width+2*x, input.height+2*y};
}
