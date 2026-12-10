// The child is the rolling track. Wheel-center travel accounts for the track's
// turning angle, giving hypotrochoids/epitrochoids on circular tracks.
bool evaluate_spirograph_path(const CanonicalPath& input, const BendIntent& intent,
    double tolerance, CanonicalPath& output, std::size_t& segment_count,
    const BendEvaluationContext& context) {
  constexpr std::size_t budget = 131072;
  const auto& settings = intent.spirograph;
  output.fill_rule = input.fill_rule;
  if (settings.travel_length == 0.0) return true;
  std::size_t remaining = budget;
  const auto contours = flatten_source_contours(input,
      std::max(1.0e-5, tolerance * .25), &remaining);
  if (remaining == 0) return false;
  Rect bounds;
  bool first_bound = true;
  std::size_t work{};
  for (const auto& contour : contours) {
    if (contour.points.empty()) continue;
    std::vector<double> cumulative(contour.points.size(), 0.0);
    for (std::size_t i = 1; i < contour.points.size(); ++i)
      cumulative[i] = cumulative[i - 1] + std::hypot(
          contour.points[i].x - contour.points[i - 1].x,
          contour.points[i].y - contour.points[i - 1].y);
    const double closing = contour.closed ? std::hypot(
        contour.points.front().x - contour.points.back().x,
        contour.points.front().y - contour.points.back().y) : 0.0;
    const double length = cumulative.back() + closing;
    if (!is_finite(length)) return false;
    if (length <= 1.0e-12) continue;
    const double travel = settings.travel_length, cycle = settings.cycle_length;
    const double legs = std::floor(travel / length) + 1;
    const double turns = std::floor(travel / cycle) + 1;
    if (legs * (cumulative.size() + 1) + turns * (8 + settings.radius_profile.size()) > budget)
      return false;

    // The typed sampler keeps the source path and element, so point-selection Fields see
    // their members.
    PathFieldInfluence fields(context, input, &intent);
    fields.element(contour.sources.front().first);
    struct Sample { Point point; std::size_t element; };
    struct SourceSample { Point point; std::size_t element; double parameter; };
    const auto source_at = [&](double d) -> SourceSample {
      if (contour.closed) { d = std::fmod(d, length); if (d < 0.0) d += length; }
      else d = std::clamp(d, 0.0, length);
      const auto upper = std::lower_bound(cumulative.begin(), cumulative.end(), d);
      Point center;
      std::size_t element;
      double parameter;
      if (upper == cumulative.begin()) {
        center = contour.points.front();
        const auto source = contour.sources.front(); element = source.first; parameter = source.second;
      } else if (upper == cumulative.end()) {
        const double t = closing > 0.0 ? (d - cumulative.back()) / closing : 0.0;
        center = lerp(contour.points.back(), contour.points.front(), t);
        element = contour.closing_element; parameter = t;
      } else {
        const auto next = static_cast<std::size_t>(upper - cumulative.begin());
        const double span = cumulative[next] - cumulative[next - 1];
        const double t = span > 0.0 ? (d - cumulative[next - 1]) / span : 0.0;
        center = lerp(contour.points[next - 1], contour.points[next], t);
        const auto source = contour.sources[next]; element = source.first;
        const auto previous = contour.sources[next - 1];
        parameter = std::lerp(previous.first == element ? previous.second : 0.0, source.second, t);
        const auto& segment = input.elements[element];
        if (segment.verb == PathVerb::quadratic || segment.verb == PathVerb::cubic) {
          // Arc-length leaves locate a parameter, not a faceted source tangent.
          // Sampling the original curve keeps large normal offsets continuous.
          const auto& preceding = input.elements[element - 1];
          const Point start = preceding.points[preceding.verb == PathVerb::cubic ? 2 :
                                                preceding.verb == PathVerb::quadratic ? 1 : 0];
          center = segment.verb == PathVerb::quadratic
              ? quadratic(start, segment.points[0], segment.points[1], parameter)
              : cubic_point(start, segment.points[0], segment.points[1], segment.points[2], parameter);
        }
      }
      return {center, element, parameter};
    };
    const double delta = std::max(length * 1.0e-6, std::min(length * .01, tolerance * .25));
    const auto tangent_at = [&](double d) {
      const auto a = source_at(d - delta).point, b = source_at(d + delta).point;
      return normalized({b.x - a.x, b.y - a.y});
    };
    double area{};
    for (std::size_t i = 0; i < contour.points.size(); ++i) {
      const auto a = contour.points[i], b = contour.points[(i + 1) % contour.points.size()];
      area += a.x * b.y - a.y * b.x;
    }
    const double winding = contour.closed && area < 0.0 ? -1.0 : 1.0;
    const double wheel_radius = cycle / (2.0 * std::numbers::pi);
    const bool outside = settings.alignment == SpirographAlignment::outside;
    const double wheel_offset = settings.alignment == SpirographAlignment::centered
        ? 0.0 : outside ? wheel_radius : -wheel_radius;
    const double center_offset = settings.path_offset + (settings.rotating_pen ? wheel_offset : 0.0);

    // Unwrap the source frame once per contour, including the lap seam. Extra
    // marks bracket authored corners, where the existing smooth normal turns.
    std::vector<double> marks = cumulative, headings, wheel_distances;
    marks.push_back(length);
    if (settings.rotating_pen) {
      for (std::size_t i = 0; i < cumulative.size(); ++i) {
        if (contour.sources[i].second != 1.0) continue;
        marks.push_back(std::clamp(cumulative[i] - delta, 0.0, length));
        marks.push_back(std::clamp(cumulative[i] + delta, 0.0, length));
      }
      if (contour.closed) marks.push_back(std::max(0.0, length - delta));
    }
    std::ranges::sort(marks);
    marks.erase(std::unique(marks.begin(), marks.end()), marks.end());
    if (settings.rotating_pen) {
      for (const auto d : marks) {
        const auto tangent = tangent_at(d);
        double heading = std::atan2(tangent.y, tangent.x);
        if (!headings.empty()) heading = headings.back() + std::remainder(
            heading - headings.back(), 2.0 * std::numbers::pi);
        headings.push_back(heading);
        wheel_distances.push_back(d + center_offset * winding * (heading - headings.front()));
      }
    }
    const auto wheel_distance_at = [&](double d, Point tangent) {
      auto upper = std::upper_bound(marks.begin(), marks.end(), d);
      const auto i = std::clamp<std::size_t>(upper - marks.begin(), 1, marks.size() - 1);
      const double t = (d - marks[i - 1]) / (marks[i] - marks[i - 1]);
      const double reference = std::lerp(headings[i - 1], headings[i], t);
      const double heading = reference + std::remainder(
          std::atan2(tangent.y, tangent.x) - reference, 2.0 * std::numbers::pi);
      // Signed arc length of the parallel wheel-center path. Keeping the sign
      // also defines continuous creative offsets past a track's curvature cusp.
      return d + center_offset * winding * (heading - headings.front());
    };
    std::vector<double> local_stops = marks;
    if (settings.rotating_pen) {
      for (std::size_t i = 1; i < marks.size(); ++i) {
        const double steps = std::ceil(8.0 * std::abs(wheel_distances[i] - wheel_distances[i - 1]) / cycle);
        if (!is_finite(steps) || steps + local_stops.size() > budget) return false;
        for (std::size_t j = 1; j < static_cast<std::size_t>(steps); ++j)
          local_stops.push_back(std::lerp(marks[i - 1], marks[i], j / steps));
      }
    }
    // Preserve source corners, wheel turns and authored profile knots on every
    // lap/return. The profile remains parameterized by track travel / cycle.
    std::vector<double> stops{0.0, travel};
    const auto stop = [&](double distance) {
      if (distance > 0.0 && distance < travel) stops.push_back(distance);
    };
    for (std::size_t leg = 0; leg < static_cast<std::size_t>(legs); ++leg) {
      for (double d : local_stops)
        stop(leg * length + (!contour.closed && leg % 2 ? length - d : d));
      if (stops.size() > budget * 4) return false;
    }
    for (std::size_t turn = 0; turn < static_cast<std::size_t>(turns); ++turn) {
      for (unsigned step = 0; step < 8; ++step) stop((turn + step / 8.0) * cycle);
      for (const auto& point : settings.radius_profile) stop((turn + point.position) * cycle);
      if (stops.size() > budget * 4) return false;
    }
    std::ranges::sort(stops);
    stops.erase(std::unique(stops.begin(), stops.end()), stops.end());
    const auto start_tangent = tangent_at(0.0);
    const double start_angle = std::atan2(-winding * start_tangent.x, winding * start_tangent.y)
        + (outside ? std::numbers::pi : 0.0);
    const auto sample = [&](double distance, bool left_limit = false) -> Sample {
      // Derive the lap and its local distance together. Separate fmod/floor
      // operations can disagree at N * length, applying an extra lap of spin.
      double laps = distance / length;
      const double boundary = std::round(laps);
      const bool at_boundary = std::abs(laps - boundary) <=
          4 * std::numeric_limits<double>::epsilon() * std::max(1.0, laps);
      if (at_boundary) laps = boundary;
      const auto leg = static_cast<std::size_t>(std::floor(laps));
      double d = at_boundary ? 0.0 : std::clamp(distance - leg * length, 0.0, length);
      if (!contour.closed && leg % 2) d = length - d;
      const auto [center, element, parameter] = source_at(d);
      const double turn = distance / cycle, nearest = std::round(turn);
      double phase = turn - std::floor(turn);
      if (std::abs(turn - nearest) <= 4 * std::numeric_limits<double>::epsilon() * std::max(1.0, turn))
        phase = left_limit && nearest > 0 ? 1.0 : 0.0;
      const double weight = std::clamp(evaluate_spline_profile(settings.radius_profile, phase).value_or(0.0), 0.0, 1.0);
      fields.element(element);
      const double influence = std::clamp(fields.amount(center, parameter), 0.0, 1.0);
      const double radius = settings.amplitude * weight * influence;
      const auto tangent = tangent_at(d);
      const Point outward{winding * tangent.y, -winding * tangent.x};
      const Point wheel_center{center.x + center_offset * outward.x,
                               center.y + center_offset * outward.y};
      if (!settings.rotating_pen) {
        // Use the source orientation on return legs, avoiding a normal flip at
        // an open endpoint. Central differences also preserve authored corners.
        return {{wheel_center.x - radius * tangent.y, wheel_center.y + radius * tangent.x}, element};
      }
      double rolling = wheel_distance_at(d, tangent);
      if (!contour.closed && leg % 2) rolling = wheel_distances.back() - rolling;
      rolling += leg * wheel_distances.back();
      const double angle = start_angle + (outside ? winding : -winding) * rolling / wheel_radius;
      return {{wheel_center.x + radius * std::cos(angle), wheel_center.y + radius * std::sin(angle)}, element};
    };
    const auto emit = [&](Sample value, bool move = false) {
      if (!finite_point(value.point) || output.elements.size() >= budget) return false;
      const auto index = output.elements.size();
      output.elements.push_back({move ? PathVerb::move : PathVerb::line, {value.point, {}, {}}});
      inherit_selection(input, value.element, output, index);
      include_point(bounds, first_bound, value.point);
      if (!move) ++segment_count;
      return true;
    };
    auto previous = sample(0.0);
    if (!emit(previous, true)) return false;
    const auto subdivide = [&](auto&& self, double a, Sample pa, double b, Sample pb,
                               unsigned depth, const Sample* known_middle = nullptr) -> bool {
      if (++work > budget * 4) return false;
      const double middle = std::midpoint(a, b);
      const auto pm = known_middle ? *known_middle : sample(middle);
      const std::array probes{sample(std::lerp(a, b, .25)), pm, sample(std::lerp(a, b, .75))};
      double error{};
      for (std::size_t i = 0; i < probes.size(); ++i) {
        const double t = (i + 1) * .25;
        const auto& actual = probes[i];
        const auto linear = lerp(pa.point, pb.point, t);
        if (!finite_point(actual.point)) return false;
        error = std::max(error, std::hypot(actual.point.x - linear.x, actual.point.y - linear.y));
      }
      if (error <= tolerance * .75) return emit(pb);
      if (depth == 20 || middle == a || middle == b) return false;
      return self(self, a, pa, middle, pm, depth + 1, &probes.front()) &&
             self(self, middle, pm, b, pb, depth + 1, &probes.back());
    };
    for (std::size_t i = 1; i < stops.size(); ++i) {
      const auto start = sample(stops[i - 1]);
      // Unmatched user-edited endpoints produce an explicit radial seam.
      if (std::hypot(start.point.x - previous.point.x, start.point.y - previous.point.y) > 1.0e-9 &&
          !emit(start)) return false;
      const auto end = sample(stops[i], true);
      if (!subdivide(subdivide, stops[i - 1], start, stops[i], end, 0)) return false;
      previous = end;
    }
  }
  output.bounds = first_bound ? Rect{} : bounds;
  return true;
}
