namespace {
constexpr double blend_radians = 0.017453292519943295;
bool polar_blend(BlendColorSpace space) {
  return space == BlendColorSpace::oklch || space == BlendColorSpace::lch;
}

std::array<double, 4> blend_coordinates(Color color, BlendColorSpace space) {
  if (space == BlendColorSpace::oklch || space == BlendColorSpace::oklab) {
    const auto value = animation_oklch(color);
    if (space == BlendColorSpace::oklch)
      return {value.lightness, value.chroma, value.hue, value.alpha};
    return {value.lightness, value.chroma * std::cos(value.hue * blend_radians),
        value.chroma * std::sin(value.hue * blend_radians), value.alpha};
  }
  color = color_in_space(color, space == BlendColorSpace::srgb
      ? ColorSpace::srgb : ColorSpace::linear_srgb);
  if (space == BlendColorSpace::srgb || space == BlendColorSpace::linear_srgb)
    return {color.red, color.green, color.blue, color.alpha};
  // Linear sRGB -> Bradford-adapted D50 XYZ -> CIELAB. No gamut clipping.
  const double x = (.436065742824811 * color.red + .385151468833791 * color.green +
      .143078454422642 * color.blue) / .964295676429568;
  const double y = .222493191756237 * color.red + .716887053823882 * color.green +
      .060619754419882 * color.blue;
  const double z = (.013923904500943 * color.red + .097081285665746 * color.green +
      .714099358400515 * color.blue) / .825104602510460;
  const auto f = [](double v) { return v > 216.0 / 24389.0
      ? std::cbrt(v) : (24389.0 / 27.0 * v + 16.0) / 116.0; };
  const double l = 116.0 * f(y) - 16.0, a = 500.0 * (f(x) - f(y)),
      b = 200.0 * (f(y) - f(z));
  return space == BlendColorSpace::lch
      ? std::array<double, 4>{l, std::hypot(a, b), std::atan2(b, a) / blend_radians, color.alpha}
      : std::array<double, 4>{l, a, b, color.alpha};
}

Color blend_rgb(std::array<double, 4> v, BlendColorSpace space) {
  if (space == BlendColorSpace::oklch)
    return animation_rgb({v[0], v[1], v[2], v[3]});
  if (space == BlendColorSpace::oklab) {
    // Keep the Cartesian mode Cartesian: no polar conversion per sample.
    const auto cube = [](double value) { return value * value * value; };
    const double l = cube(v[0] + .3963377774 * v[1] + .2158037573 * v[2]),
        m = cube(v[0] - .1055613458 * v[1] - .0638541728 * v[2]),
        s = cube(v[0] - .0894841775 * v[1] - 1.2914855480 * v[2]);
    return {4.0767416621 * l - 3.3077115913 * m + .2309699292 * s,
        -1.2684380046 * l + 2.6097574011 * m - .3413193965 * s,
        -.0041960863 * l - .7034186147 * m + 1.7076147010 * s,
        v[3], ColorSpace::linear_srgb};
  }
  if (space == BlendColorSpace::srgb || space == BlendColorSpace::linear_srgb)
    return color_in_space({v[0], v[1], v[2], v[3], space == BlendColorSpace::srgb
        ? ColorSpace::srgb : ColorSpace::linear_srgb}, ColorSpace::linear_srgb);
  if (space == BlendColorSpace::lch) {
    const double hue = v[2] * blend_radians;
    v[2] = v[1] * std::sin(hue); v[1] *= std::cos(hue);
  }
  const auto inverse = [](double v) { return v > 6.0 / 29.0
      ? v * v * v : (116.0 * v - 16.0) * 27.0 / 24389.0; };
  const double fy = (v[0] + 16.0) / 116.0;
  const double x = .964295676429568 * inverse(fy + v[1] / 500.0),
      y = inverse(fy), z = .825104602510460 * inverse(fy - v[2] / 200.0);
  return {3.13413595699587 * x - 1.61738633216125 * y - .490661946008353 * z,
      -.97879550291209 * x + 1.91625456725952 * y + .0334427311613195 * z,
      .0719553798841168 * x - .228976826415833 * y + 1.40538605832413 * z,
      v[3], ColorSpace::linear_srgb};
}
}  // namespace

BlendColorInterpolator::BlendColorInterpolator(Color left, Color right, BlendColorSpace mode,
                                               bool longest_hue_route) noexcept
    : from(left), to(right), space(mode), a(blend_coordinates(left, mode)), b(blend_coordinates(right, mode)) {
  if (!polar_blend(space)) return;
  const double neutral = space == BlendColorSpace::oklch ? 1e-6 : 1e-4;
  const bool powerless_a = a[1] < neutral || a[3] == 0.0;
  const bool powerless_b = b[1] < neutral || b[3] == 0.0;
  if (powerless_a) a[2] = b[2];
  if (powerless_b) b[2] = a[2];
  const double delta = powerless_a || powerless_b ? 0.0 : color_hue_delta(a[2], b[2],
      longest_hue_route ? ColorHueRoute::longest : ColorHueRoute::shortest);
  b[2] = a[2] + delta;
}

Color BlendColorInterpolator::sample(double t) const noexcept {
  if (t <= 0.0) return from;
  if (t >= 1.0) return to;
  std::array<double, 4> value{};
  value[3] = a[3] + (b[3] - a[3]) * t;
  for (std::size_t i = 0; i < 3; ++i)
    value[i] = polar_blend(space) && i == 2 ? a[i] + (b[i] - a[i]) * t
        : value[3] > 0.0 ? (a[i] * a[3] * (1.0 - t) + b[i] * b[3] * t) / value[3] : 0.0;
  return blend_rgb(value, space);
}

namespace {
std::array<double, 4> spline_variables(const std::array<double, 4>& value, BlendColorSpace space) noexcept {
  return {value[0] * value[3], value[1] * value[3],
          polar_blend(space) ? value[2] : value[2] * value[3], value[3]};
}
}  // namespace

std::array<double, 4> BlendColorInterpolator::start_variables() const noexcept {
  return spline_variables(a, space);
}

std::array<double, 4> BlendColorInterpolator::end_variables() const noexcept {
  return spline_variables(b, space);
}

// Mirrors blendPreparedSpline in skia_blend_color_sksl.hpp: overshoot cannot
// make alpha leave [0, 1] or a polar chroma negative.
Color BlendColorInterpolator::sample(double t, const BlendColorSplineSegment& spline) const noexcept {
  if (t <= 0.0) return from;
  if (t >= 1.0) return to;
  const auto start = start_variables();
  const auto end = end_variables();
  std::array<double, 4> curve{};
  for (std::size_t i = 0; i < 4; ++i)
    curve[i] = blend_hermite(start[i], end[i], spline.start[i], spline.end[i], t);
  std::array<double, 4> value{};
  value[3] = std::clamp(curve[3], 0.0, 1.0);
  for (std::size_t i = 0; i < 3; ++i)
    value[i] = polar_blend(space) && i == 2 ? curve[i]
        : value[3] > 0.0 ? curve[i] / value[3] : 0.0;
  if (polar_blend(space)) value[1] = std::max(value[1], 0.0);
  return blend_rgb(value, space);
}

std::vector<BlendColorSplineSegment> blend_color_spline(
    std::span<const Color> colors, BlendColorSpace space, bool longest_hue_route, BlendSpline mode) {
  if (mode == BlendSpline::linear || colors.size() < 3) return {};
  const std::size_t segments = colors.size() - 1;
  // Each segment's own hue route and neutral-hue borrowing define its slopes.
  std::array<std::vector<double>, 4> slopes;
  for (std::size_t segment = 0; segment < segments; ++segment) {
    const BlendColorInterpolator pair{colors[segment], colors[segment + 1], space, longest_hue_route};
    const auto start = pair.start_variables();
    const auto end = pair.end_variables();
    for (std::size_t i = 0; i < 4; ++i) slopes[i].push_back(end[i] - start[i]);
  }
  std::array<std::vector<double>, 4> tangents;
  for (std::size_t i = 0; i < 4; ++i) tangents[i] = blend_spline_tangents(slopes[i], mode);
  std::vector<BlendColorSplineSegment> result(segments);
  for (std::size_t segment = 0; segment < segments; ++segment)
    for (std::size_t i = 0; i < 4; ++i) {
      result[segment].start[i] = tangents[i][segment];
      result[segment].end[i] = tangents[i][segment + 1];
    }
  return result;
}

Color BlendColorInterpolationCache::sample(Color a, Color b, double t,
                                           const BlendColorSplineSegment* spline) {
  if (!spline) return sample(a, b, t);
  for (const auto& pair : pairs_)
    if (pair.from == a && pair.to == b) return pair.sample(t, *spline);
  BlendColorInterpolator pair{a, b, space_, longest_hue_route_};
  if (pairs_.size() < 512) pairs_.push_back(pair);
  return pair.sample(t, *spline);
}

Color BlendColorInterpolationCache::sample(Color a, Color b, double t) {
  for (const auto& pair : pairs_)
    if (pair.from == a && pair.to == b) return pair.sample(t);
  BlendColorInterpolator pair{a, b, space_, longest_hue_route_};
  if (pairs_.size() < 512) pairs_.push_back(pair);
  return pair.sample(t);
}

std::array<double, 4> blend_color_coordinates(Color color, BlendColorSpace space) noexcept {
  return blend_coordinates(color, space);
}

Color blend_color_from_coordinates(std::array<double, 4> coordinates, BlendColorSpace space) noexcept {
  return blend_rgb(coordinates, space);
}

Color interpolate_blend_color(Color a, Color b, double t, BlendColorSpace space,
                              bool longest_hue_route) noexcept {
  return BlendColorInterpolator{a, b, space, longest_hue_route}.sample(std::clamp(t, 0.0, 1.0));
}
