// Interpolate uniform samples with a C2 cubic spline. Open contours use natural
// end conditions; closed contours solve the same system periodically at the seam.
CanonicalPath smooth_resampled_path(const std::vector<Point>& points, bool closed) {
  const std::size_t count = points.size();
  if (count < 3) return make_path(points, closed);

  std::vector<Point> tangents(count);
  std::vector<double> diagonal(count, 4.0);
  std::vector<double> correction(closed ? count : 0, 0.0);
  for (std::size_t index = 0; index < count; ++index) {
    const Point previous = points[index == 0 ? (closed ? count - 1 : 0) : index - 1];
    const Point next = points[index + 1 == count ? (closed ? 0 : index) : index + 1];
    tangents[index] = mul(sub(next, previous), 3.0);
  }
  if (closed) {
    // Sherman-Morrison reduces the two periodic corner entries to one extra
    // right-hand side, sharing the linear-time tridiagonal factorization.
    diagonal.front() = 8.0;
    diagonal.back() = 4.25;
    correction.front() = -4.0;
    correction.back() = 1.0;
  } else {
    diagonal.front() = diagonal.back() = 2.0;
  }
  for (std::size_t index = 1; index < count; ++index) {
    const double factor = 1.0 / diagonal[index - 1];
    diagonal[index] -= factor;
    tangents[index] = sub(tangents[index], mul(tangents[index - 1], factor));
    if (closed) correction[index] -= correction[index - 1] * factor;
  }
  tangents.back() = mul(tangents.back(), 1.0 / diagonal.back());
  if (closed) correction.back() /= diagonal.back();
  for (std::size_t index = count - 1; index-- > 0;) {
    tangents[index] = mul(sub(tangents[index], tangents[index + 1]),
                          1.0 / diagonal[index]);
    if (closed)
      correction[index] = (correction[index] - correction[index + 1]) / diagonal[index];
  }
  if (closed) {
    const Point factor = mul(sub(tangents.front(), mul(tangents.back(), 0.25)),
        1.0 / (1.0 + correction.front() - 0.25 * correction.back()));
    for (std::size_t index = 0; index < count; ++index)
      tangents[index] = sub(tangents[index], mul(factor, correction[index]));
  }

  CanonicalPath path;
  path.elements.reserve(count + (closed ? 2 : 0));
  path.elements.push_back({PathVerb::move, {{points.front(), {}, {}}}});
  const std::size_t segments = closed ? count : count - 1;
  for (std::size_t index = 0; index < segments; ++index) {
    const std::size_t next = (index + 1) % count;
    path.elements.push_back({PathVerb::cubic, {{
        add(points[index], mul(tangents[index], 1.0 / 3.0)),
        sub(points[next], mul(tangents[next], 1.0 / 3.0)), points[next]}}});
  }
  if (closed) path.elements.push_back({PathVerb::close, {}});
  update_bounds(path);
  return path;
}
