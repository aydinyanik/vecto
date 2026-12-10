// Fit in screen metrics first, then approximate its inverse image. Mapping four
// Bezier controls directly would change the curve at mouse release.
void project_pencil_fit(geometry::PencilFitResult& fit, const ProjectiveTransform& backward) {
  const auto forward = backward.inverted();
  if (!forward) { fit.error = "Pencil plane cannot be inverted"; return; }
  std::vector<geometry::FittedPencilCubic> projected;
  const auto append = [&](auto&& self, std::array<Point, 4> screen,
                          const geometry::FittedPencilCubic& original, unsigned depth) -> bool {
    if (projected.size() >= 8192) return false;
    const auto a = backward.map(screen[0]), b = backward.map(screen[3]);
    const auto ta = backward.differential(screen[0], subtract(screen[1], screen[0]));
    const auto tb = backward.differential(screen[3], subtract(screen[2], screen[3]));
    if (!a || !b || !ta || !tb || !forward->in_front(*a) || !forward->in_front(*b)) return false;
    const auto c1 = add(*a, *ta), c2 = add(*b, *tb);
    double error{};
    for (double t : {0.125, 0.25, 0.5, 0.75, 0.875}) {
      const auto p = forward->map(cubic_point(*a, c1, c2, *b, t));
      if (!p) return false;
      const auto target = cubic_point(screen[0], screen[1], screen[2], screen[3], t);
      error = std::max(error, std::hypot(p->x - target.x, p->y - target.y));
    }
    if (error > 0.1) {
      if (depth == 18) return false;
      const auto halves = split_cubic(screen, 0.5);
      return self(self, halves.left, original, depth + 1) && self(self, halves.right, original, depth + 1);
    }
    auto cubic = original;
    cubic.start = *a; cubic.control1 = c1; cubic.control2 = c2; cubic.end = *b;
    projected.push_back(cubic);
    return true;
  };
  for (const auto& cubic : fit.cubics)
    if (!append(append, {cubic.start, cubic.control1, cubic.control2, cubic.end}, cubic, 0)) {
      fit.error = "Pencil stroke reached the perspective horizon or curve budget";
      return;
    }
  fit.cubics = std::move(projected);
  // Pressure is authored against source arc length, while stabilization/fitting
  // uses screen distance. Transport the existing pressure samples accordingly.
  std::vector<std::pair<double, double>> lengths{{0, 0}};
  Point previous = fit.cubics.front().start;
  auto previous_screen = forward->map(previous);
  double source_length{}, screen_length{};
  for (const auto& cubic : fit.cubics) for (unsigned i = 1; i <= 16; ++i) {
    const auto point = cubic_point(cubic.start, cubic.control1, cubic.control2, cubic.end, i / 16.0);
    const auto screen = forward->map(point);
    if (!screen || !previous_screen) { fit.error = "Invalid Pencil pressure mapping"; return; }
    source_length += std::hypot(point.x - previous.x, point.y - previous.y);
    screen_length += std::hypot(screen->x - previous_screen->x, screen->y - previous_screen->y);
    lengths.emplace_back(screen_length, source_length);
    previous = point; previous_screen = screen;
  }
  if (source_length > 1e-9 && screen_length > 1e-9) for (auto& knot : fit.pressure) {
    const double distance = knot.position * screen_length;
    const auto hi = std::lower_bound(lengths.begin() + 1, lengths.end(), distance,
        [](const auto& pair, double value) { return pair.first < value; });
    if (hi == lengths.end()) { knot.position = 1; continue; }
    const auto lo = std::prev(hi);
    const auto t = std::clamp((distance - lo->first) / std::max(1e-12, hi->first - lo->first), 0.0, 1.0);
    knot.position = (lo->second + t * (hi->second - lo->second)) / source_length;
  }
}

std::shared_ptr<const CanonicalPath> pencil_fit_path(const geometry::PencilFitResult& fit, bool closed) {
  auto path = std::make_shared<CanonicalPath>();
  if (!fit) return path;
  path->elements.push_back({PathVerb::move, {fit.cubics.front().start}});
  double min_x = fit.cubics.front().start.x, max_x = min_x;
  double min_y = fit.cubics.front().start.y, max_y = min_y;
  for (const auto& cubic : fit.cubics) {
    path->elements.push_back({PathVerb::cubic, {cubic.control1, cubic.control2, cubic.end}});
    for (const auto p : {cubic.start, cubic.control1, cubic.control2, cubic.end}) {
      min_x = std::min(min_x, p.x); max_x = std::max(max_x, p.x);
      min_y = std::min(min_y, p.y); max_y = std::max(max_y, p.y);
    }
  }
  if (closed) path->elements.push_back({PathVerb::close, {}});
  path->bounds = {min_x, min_y, max_x - min_x, max_y - min_y};
  return path;
}
