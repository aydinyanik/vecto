std::pair<Segment, Segment> split_segment(Point start,
                                          const Segment& segment, double t) {
  if (segment.line) {
    const Point point = lerp(start, segment.end, t);
    Segment left = segment;
    Segment right = segment;
    left.c1 = start;
    left.c2 = point;
    left.end = point;
    right.c1 = point;
    right.c2 = segment.end;
    return {left, right};
  }
  const Point p01 = lerp(start, segment.c1, t);
  const Point p12 = lerp(segment.c1, segment.c2, t);
  const Point p23 = lerp(segment.c2, segment.end, t);
  const Point p012 = lerp(p01, p12, t);
  const Point p123 = lerp(p12, p23, t);
  const Point point = lerp(p012, p123, t);
  return {{p01, p012, point, segment.line, segment.element, segment.connection, segment.source},
          {p123, p23, segment.end, segment.line, segment.element, segment.connection, segment.source}};
}

// Nullopt once the output would exceed `budget` segments (Field-driven counts reach
// 4096 per segment): the same refusal as the result's segment check, before allocating.
std::optional<std::vector<Curve>> subdivided(std::vector<Curve> curves,
                                             std::uint32_t divisions,
                                             const GenerateEvaluationContext& context,
                                             std::size_t budget) {
  std::size_t count{};
  for (auto& curve : curves) {
    std::vector<Segment> output;
    Point start = curve.start;
    std::uint32_t field_index{};
    std::size_t previous = curve.start_site.element;
    // An anchor the Input left unselected (point sets only); the closing segment
    // ends at the contour's first anchor.
    const auto held = [&](const CanonicalPath* path, std::size_t element) {
      if (!context.input_held || !path) return false;
      if (element < path->elements.size() && path->elements[element].verb == PathVerb::close)
        element = curve.start_site.element;
      return context.input_held(*path, element);
    };
    for (const auto& source : curve.segments) {
      // A point set subdivides only the segments between two of its members.
      if (held(source.source, previous) || held(source.source, source.element)) {
        if (++count > budget) return std::nullopt;
        output.push_back(source);
        start = source.end;
        previous = source.element;
        continue;
      }
      std::vector<double> split_parameters;
      if (context.parameter_influence || context.parameter_value) {
        const std::size_t probes =
            std::clamp<std::size_t>(divisions * 4, 16, 256);
        std::vector<double> cumulative{0.0};
        cumulative.reserve(probes + 1);
        for (std::size_t probe = 0; probe < probes; ++probe) {
          const double t = (static_cast<double>(probe) + 0.5) / probes;
          const Point point = source.line ? lerp(start, source.end, t)
              : cubic_point(start, source.c1, source.c2, source.end, t);
          const double local_divisions = std::clamp(curve.source
              ? context.value("subdivide.divisions", divisions, point, field_index++, *curve.source,
                              CurveSite{previous, source.element, t}, 1.0)
              : context.value("subdivide.divisions", divisions, point, field_index++, 1.0), 1.0, 4096.0);
          cumulative.push_back(cumulative.back() + local_divisions);
        }
        const double average = cumulative.back() / probes;
        const auto intervals = std::clamp<std::uint32_t>(
            static_cast<std::uint32_t>(std::lround(average)), 1, 4096);
        for (std::uint32_t split = 1; split < intervals; ++split) {
          const double target = cumulative.back() * split / intervals;
          const auto upper =
              std::upper_bound(cumulative.begin(), cumulative.end(), target);
          const std::size_t probe = std::clamp<std::size_t>(
              static_cast<std::size_t>(upper - cumulative.begin() - 1), 0,
              probes - 1);
          const double span = cumulative[probe + 1] - cumulative[probe];
          const double local = span > kEpsilon
              ? (target - cumulative[probe]) / span : 0.0;
          split_parameters.push_back((probe + local) / probes);
        }
      } else {
        for (std::uint32_t split = 1; split < divisions; ++split)
          split_parameters.push_back(static_cast<double>(split) / divisions);
      }
      Segment remainder = source;
      Point remainder_start = start;
      double previous_t{};
      count += split_parameters.size() + 1;
      if (count > budget) return std::nullopt;
      for (double t : split_parameters) {
        const double relative_t = (t - previous_t) / (1.0 - previous_t);
        auto [left, right] =
            split_segment(remainder_start, remainder, relative_t);
        output.push_back(left);
        remainder_start = left.end;
        remainder = right;
        previous_t = t;
      }
      output.push_back(remainder);
      start = source.end;
      previous = source.element;
    }
    curve.segments = std::move(output);
  }
  return curves;
}
