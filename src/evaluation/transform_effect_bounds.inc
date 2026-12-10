namespace {
// Owner-space map of a Transform FX without Fields, pivoting about the incoming frame.
AffineTransform uniform_raster_transform(const RasterTransformSettings& t, Rect source) noexcept {
  const double cx = source.x + source.width * .5, cy = source.y + source.height * .5;
  const double angle = t.rotation * std::numbers::pi / 180.;
  const double sx = t.scale_x, sy = t.uniform_scale ? sx : t.scale_y;
  const double a = std::cos(angle)*sx, b = std::sin(angle)*sx;
  const double c = -std::sin(angle)*sy, d = std::cos(angle)*sy;
  const double px = cx+t.pivot_x, py = cy+t.pivot_y;
  return {a,b,c,d,px+t.position_x-a*px-c*py,py+t.position_y-b*px-d*py};
}

// Position X/Y Fields alone keep the transform uniform and translate it per pixel. Other
// parameters carry constant maps (a Field-driven Transform maps them all); their values
// replace the authored ones. `range` is the signed position range as
// {lo_x, lo_y, hi_x - lo_x, hi_y - lo_y}. Empty for other Fields.
struct PositionFields { RasterTransformSettings uniform; Rect range; };
std::optional<PositionFields> position_fields(const EvaluatedEffect& effect) noexcept {
  auto t = effect.transform;
  double lx = t.position_x, hx = lx, ly = t.position_y, hy = ly;
  for (const auto& map : effect.parameter_maps) {
    // A target no Field layer reaches has an empty signed range at its authored value.
    const bool uniform = !map.pixels && !map.color_range && !map.object_field && !map.optical_flow &&
        !map.curvature && !map.growth && !map.noise && !map.pass_program && map.support_minimum == map.support_maximum;
    const double low = map.support_minimum, high = map.support_maximum;
    if (map.property == "transform.position_x") { lx = low; hx = high; }
    else if (map.property == "transform.position_y") { ly = low; hy = high; }
    else if (!uniform) return std::nullopt;
    else if (map.property == "transform.rotation") t.rotation = low;
    else if (map.property == "transform.scale_x") t.scale_x = low;
    else if (map.property == "transform.scale_y") t.scale_y = low;
    else if (map.property == "transform.pivot_x") t.pivot_x = low;
    else if (map.property == "transform.pivot_y") t.pivot_y = low;
    else if (map.property != "opacity") return std::nullopt;
  }
  return PositionFields{t, {lx, ly, std::max(0.0, hx - lx), std::max(0.0, hy - ly)}};
}
// The Transform's uniform part with its position at the range minimum.
AffineTransform positioned_transform(const PositionFields& fields, Rect source) noexcept {
  auto t = fields.uniform;
  t.position_x = fields.range.x; t.position_y = fields.range.y;
  return uniform_raster_transform(t, source);
}
Rect widened(Rect bounds, Rect range) noexcept {
  return {bounds.x, bounds.y, bounds.width + range.width, bounds.height + range.height};
}

Rect transform_effect_bounds(Rect input, const EvaluatedEffect& effect, AffineTransform matrix) noexcept {
  const auto to_owner = inverse(matrix);
  if (!to_owner) return input;
  const Rect source = effect.transform_source_bounds.empty()
      ? transformed_bounds(input, *to_owner) : effect.transform_source_bounds;
  const auto& t = effect.transform;
  if (t.wrap) return united(input, transformed_bounds(source, matrix));
  const double cx = source.x + source.width * .5, cy = source.y + source.height * .5;
  Rect output;
  if (const auto fields = position_fields(effect)) {
    output = transformed_bounds(widened(transformed_bounds(source, positioned_transform(*fields, source)), fields->range), matrix);
  } else {
    const auto support = [&](std::string_view property, double base, double neutral = 0.) {
      double value = std::max(std::abs(base), std::abs(neutral));
      for (const auto& map : effect.parameter_maps) if (map.property == property) value = std::max(value, map.support);
      return value;
    };
    const double px = support("transform.pivot_x", t.pivot_x), py = support("transform.pivot_y", t.pivot_y);
    const double sx = support("transform.scale_x", t.scale_x, 1);
    const double sy = t.uniform_scale ? sx : support("transform.scale_y", t.scale_y, 1);
    // Any field-driven rotation can sweep the scaled input about its moving pivot.
    // A finite conservative envelope avoids iterative inverse solves/readbacks.
    const double radius = std::hypot((source.width*.5+px)*sx, (source.height*.5+py)*sy);
    const double x = radius+px+support("transform.position_x",t.position_x);
    const double y = radius+py+support("transform.position_y",t.position_y);
    output = transformed_bounds({cx-x,cy-y,2*x,2*y},matrix);
  }
  // The same surface carries input, output, and partial stage-opacity mixing.
  return united(input, output);
}
} // namespace
