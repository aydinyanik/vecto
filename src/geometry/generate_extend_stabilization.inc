// Bending is averaged over physical arc length, independently of Bezier spans
// and Trim's cut parameter. Only the added geometry uses this estimate.
double stable_curvature(const CanonicalPath& path, const ArcLengthTable& table,
                        bool start, double distance) {
  const auto& contour = table.contours.front();
  const auto p = terminal(path, start);
  if (!p || contour.length <= kEpsilon) return p ? outward_curvature(*p) : 0.0;
  double window = std::min(contour.length, std::max(distance * 0.25, kEpsilon));
  // Do not integrate the turning impulse at an authored hard corner. Smooth
  // joins remain in the neighborhood even when their curvatures differ.
  double available{};
  for (std::size_t index = 0; index < contour.segments.size(); ++index) {
    const auto i = start ? index : contour.segments.size() - 1 - index;
    const auto& segment = contour.segments[i];
    available += segment.length;
    if (available >= window || index + 1 == contour.segments.size()) break;
    const auto& next = contour.segments[start ? i + 1 : i - 1];
    auto a = segment.cubic, b = next.cubic;
    if (start) std::ranges::reverse(a);
    else std::ranges::reverse(b);
    if (dot(outward_tangent(a), mul(outward_tangent(b), -1)) < 1.0 - 1.0e-6) {
      window = available;
      break;
    }
  }
  if (window <= kEpsilon) return outward_curvature(*p);
  // Integrate each intersecting segment separately so a moving curvature jump
  // cannot pop across a fixed sampling grid. Four-point Gaussian quadrature.
  constexpr std::array nodes{0.0694318442029737, 0.330009478207572,
                            0.669990521792428, 0.930568155797026};
  constexpr std::array weights{0.173927422568727, 0.326072577431273,
                              0.326072577431273, 0.173927422568727};
  const double low = start ? 0.0 : contour.length - window;
  const double high = start ? window : contour.length;
  std::vector<const core::CubicSourceSpan*> sources(path.elements.size());
  for (const auto& source : path.cubic_sources)
    if (source.matches(path) && !sources[source.element]) sources[source.element] = &source;
  // Invert only the segment being integrated. A whole-contour lookup at every
  // quadrature point would repeatedly scan all preceding segments.
  ArcLengthTable interval{};
  interval.tolerance = table.tolerance;
  interval.quality = table.quality;
  interval.contours.resize(1);
  interval.contours.front().length = contour.length;
  double integral{}, normalization{};
  for (std::size_t i = 0; i < contour.segments.size(); ++i) {
    const auto& segment = contour.segments[i];
    const double a = std::max(low, segment.cumulative);
    const double b = std::min(high, segment.cumulative + segment.length);
    if (b <= a) continue;
    interval.contours.front().segments.assign(1, segment);
    for (std::size_t j = 0; j < nodes.size(); ++j) {
      const double position = a + (b - a) * nodes[j];
      const auto coordinate = path_coordinate_at(interval, 0, position / contour.length);
      const auto& cubic = segment.cubic;
      std::array<Point, 3> d{sub(cubic[1], cubic[0]), sub(cubic[2], cubic[1]),
                             sub(cubic[3], cubic[2])};
      double t = coordinate.parameter, direction = 1.0;
      if (const auto* span = i + 1 < sources.size() ? sources[i + 1] : nullptr) {
        d = span->derivative_controls;
        t = span->parameter_start + t * (span->parameter_end - span->parameter_start);
        direction = span->parameter_end < span->parameter_start ? -1.0 : 1.0;
      }
      const Point velocity = mul(lerp(lerp(d[0], d[1], t), lerp(d[1], d[2], t), t), 3);
      const Point acceleration = mul(lerp(sub(d[1], d[0]), sub(d[2], d[1]), t), 6);
      const double speed = length(velocity);
      if (speed <= kEpsilon) continue;
      const double curvature = direction * (velocity.x * acceleration.y - velocity.y * acceleration.x) /
          (speed * speed * speed);
      const double inward = start ? position : contour.length - position;
      const double weight = (b - a) * weights[j] * (1.0 - inward / window);
      if (!std::isfinite(curvature)) continue;
      integral += curvature * weight;
      normalization += weight;
    }
  }
  return normalization > 0 ? (start ? -1 : 1) * integral / normalization : outward_curvature(*p);
}

Cubic stabilized_terminal(const Cubic& p, double curvature, double distance) {
  // A metric quadratic jet avoids extrapolating a tiny fragment's third
  // derivative. Its current endpoint/tangent are exact; bending is the estimate.
  const Point t = outward_tangent(p), n{-t.y, t.x};
  const double scale = std::max(1.0, distance);
  const Point a = mul(t, -scale / 3), b = mul(n, curvature * scale * scale / 6);
  return {p[0], add(p[0], a), add(p[0], add(mul(a, 2), b)),
          add(p[0], add(mul(a, 3), mul(b, 3)))};
}
