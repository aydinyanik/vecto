// Shares Blend's exact cubic conversion/subdivision and contour analysis. Contour
// topology changes (bridges, stroke splits) live in morph_topology.cpp.
namespace {
struct MorphMeasuredContour final {
  CubicContour curve;
  std::vector<double> knots;
  std::vector<std::size_t> elements;
  double phase{};
};

Point morph_normalized_point(Point p, Rect bounds) {
  const double scale = std::max({bounds.width, bounds.height, 1.0e-9});
  return {(p.x - bounds.x - bounds.width * 0.5) / scale,
          (p.y - bounds.y - bounds.height * 0.5) / scale};
}

// Per-contour data both role and parent passes read, computed once per input:
// recomputing areas per pair made cold preparation quadratic in parsed contours.
struct MorphContourShape final {
  std::vector<double> areas;  // signed
  std::vector<bool> closed;
  double largest{};           // signed area of the largest contour
};

MorphContourShape morph_contour_shape(const std::vector<CanonicalPath>& contours) {
  MorphContourShape shape;
  shape.areas.reserve(contours.size());
  shape.closed.reserve(contours.size());
  for (const auto& contour : contours) {
    shape.closed.push_back(cubics(contour)->closed);
    shape.areas.push_back(contour_area(contour));
    if (std::abs(shape.areas.back()) > std::abs(shape.largest)) shape.largest = shape.areas.back();
  }
  return shape;
}

bool morph_inside_bounds(Point point, Rect bounds) {
  return point.x >= bounds.x - 1.0e-9 && point.y >= bounds.y - 1.0e-9 &&
         point.x <= bounds.x + bounds.width + 1.0e-9 && point.y <= bounds.y + bounds.height + 1.0e-9;
}

int morph_contour_role(std::size_t index, const std::vector<CanonicalPath>& contours,
                       const MorphContourShape& shape) {
  if (!shape.closed[index]) return 0;
  const auto& path = contours[index];
  if (path.fill_rule == FillRule::even_odd) {
    const auto start = path.elements.front().points[0];
    std::size_t depth{};
    for (std::size_t other = 0; other < contours.size(); ++other)
      if (other != index && shape.closed[other] && morph_inside_bounds(start, contours[other].bounds) &&
          point_in_path(contours[other], start)) ++depth;
    return depth % 2 ? -1 : 1;
  }
  return shape.areas[index] * shape.largest < 0 ? -1 : 1;
}

std::vector<std::optional<std::size_t>> morph_contour_parents(
    const std::vector<CanonicalPath>& contours, const std::vector<int>& roles, const MorphContourShape& shape) {
  std::vector<std::optional<std::size_t>> parents(contours.size());
  std::vector<double> areas;
  areas.reserve(shape.areas.size());
  for (const auto area : shape.areas) areas.push_back(std::abs(area));
  for (std::size_t child = 0; child < contours.size(); ++child) {
    if (roles[child] == 0) continue;
    const auto inner = contours[child].bounds;
    for (std::size_t parent = 0; parent < contours.size(); ++parent) {
      if (roles[parent] == 0 || areas[parent] <= areas[child] + 1.0e-9 ||
          (parents[child] && areas[parent] >= areas[*parents[child]])) continue;
      const auto outer = contours[parent].bounds;
      if (inner.x < outer.x - 1.0e-9 || inner.y < outer.y - 1.0e-9 ||
          inner.x + inner.width > outer.x + outer.width + 1.0e-9 ||
          inner.y + inner.height > outer.y + outer.height + 1.0e-9) continue;
      if (point_in_path(contours[parent], contours[child].elements.front().points[0])) parents[child] = parent;
    }
  }
  return parents;
}

double morph_local_match_cost(Rect a, Rect a_frame, Rect b, Rect b_frame) {
  const auto relative = [](Rect bounds, Rect frame) {
    const double width = std::max(frame.width, 1.0e-9), height = std::max(frame.height, 1.0e-9);
    return Rect{(bounds.x - frame.x) / width, (bounds.y - frame.y) / height,
                bounds.width / width, bounds.height / height};
  };
  a = relative(a, a_frame); b = relative(b, b_frame);
  const double dx = (a.x + a.width * .5 - b.x - b.width * .5) / std::max((a.width + b.width) * .5, 1.0e-9);
  const double dy = (a.y + a.height * .5 - b.y - b.height * .5) / std::max((a.height + b.height) * .5, 1.0e-9);
  // A remote contour is a birth/death, not an obligation to transport a hole.
  // The acceptance radius is relative to contour size, never the whole word.
  return dx * dx + dy * dy;
}

// Arc-length lookup samples are measurement data, not output segment boundaries.
std::vector<double> morph_measure(const CubicContour& contour) {
  std::vector<double> knots{0.0};
  Point previous = contour.segments.front().start;
  for (const auto& segment : contour.segments)
    for (int i = 1; i <= 8; ++i) {
      const double t = double(i) / 8;
      const Point p{cubic_component(segment.start.x, segment.c1.x, segment.c2.x, segment.end.x, t),
                    cubic_component(segment.start.y, segment.c1.y, segment.c2.y, segment.end.y, t)};
      knots.push_back(knots.back() + std::max(1.0e-12, std::hypot(p.x - previous.x, p.y - previous.y)));
      previous = p;
    }
  const double length = knots.back();
  for (auto& knot : knots) knot /= length;
  return knots;
}

double morph_parameter(const MorphMeasuredContour& contour, std::size_t segment, double distance) {
  const auto first = contour.knots.begin() + segment * 8;
  distance = std::clamp(distance, *first, *(first + 8));
  const auto interval = std::min(std::size_t(7),
      std::size_t(std::upper_bound(first, first + 9, distance) - first - 1));
  return (double(interval) + (distance - first[interval]) / (first[interval + 1] - first[interval])) / 8;
}

double morph_wrapped(double position) { return position - std::floor(position); }

Point morph_measured_point(const MorphMeasuredContour& contour, double position) {
  position = contour.curve.closed ? morph_wrapped(position + contour.phase) : std::clamp(position, 0.0, 1.0);
  const auto interval = std::min(contour.knots.size() - 2,
      std::size_t(std::upper_bound(contour.knots.begin(), contour.knots.end(), position) - contour.knots.begin() - 1));
  const auto segment = interval / 8;
  const auto& c = contour.curve.segments[segment];
  const double t = morph_parameter(contour, segment, position);
  return {cubic_component(c.start.x, c.c1.x, c.c2.x, c.end.x, t),
          cubic_component(c.start.y, c.c1.y, c.c2.y, c.end.y, t)};
}

// Search in arc-length space, including starts inside a cubic or a straight edge.
// A fixed sample count bounds alignment work independently of authored point count.
void morph_align(MorphMeasuredContour& contour, Rect bounds,
                 const MorphMeasuredContour& reference, Rect reference_bounds, bool oriented = false) {
  constexpr std::size_t samples = 64;
  std::array<Point, samples> a, b;
  const double denominator = contour.curve.closed ? double(samples) : double(samples - 1);
  for (std::size_t i = 0; i < samples; ++i) {
    a[i] = morph_normalized_point(morph_measured_point(reference, double(i) / denominator), reference_bounds);
    b[i] = morph_normalized_point(morph_measured_point(contour, double(i) / denominator), bounds);
  }
  const auto squared_distance = [](Point p, Point q) {
    return (p.x - q.x) * (p.x - q.x) + (p.y - q.y) * (p.y - q.y);
  };
  if (!contour.curve.closed) {
    if (oriented) return;
    double forward{}, reverse{};
    for (std::size_t i = 0; i < samples; ++i) {
      forward += squared_distance(a[i], b[i]);
      reverse += squared_distance(a[i], b[samples - 1 - i]);
    }
    if (reverse < forward) {
      contour.curve = aligned(std::move(contour.curve), 0, true);
      std::ranges::reverse(contour.elements);
      contour.knots = morph_measure(contour.curve);
    }
    return;
  }
  double best = std::numeric_limits<double>::infinity();
  for (std::size_t shift = 0; shift < samples; ++shift) {
    double score{};
    for (std::size_t i = 0; i < samples; ++i) score += squared_distance(a[i], b[(i + shift) % samples]);
    if (score < best) { best = score; contour.phase = double(shift) / samples; }
  }
  if (best <= 1.0e-12) return;
  // Refine the best cyclic offset without moving or rotating either source.
  const double coarse = contour.phase;
  double low = contour.phase - 1.0 / samples, high = contour.phase + 1.0 / samples;
  const auto score_at = [&](double phase) {
    double score{};
    for (std::size_t i = 0; i < samples; ++i)
      score += squared_distance(a[i], morph_normalized_point(
          morph_measured_point(contour, double(i) / samples + phase - contour.phase), bounds));
    return score;
  };
  for (int i = 0; i < 20; ++i) {
    const double left = low + (high - low) / 3, right = high - (high - low) / 3;
    const double left_score = score_at(left), right_score = score_at(right);
    if (std::min(left_score, right_score) < best - 1.0e-12) {
      best = std::min(left_score, right_score);
      contour.phase = morph_wrapped(left_score < right_score ? left : right);
    }
    if (left_score < right_score) high = right;
    else low = left;
  }
  // Mirror-equal minima straddle a symmetric coarse match (circle to square):
  // keep that axis-aligned phase instead of an arbitrary small twist.
  if (contour.phase != coarse &&
      std::abs(score_at(2.0 * coarse - contour.phase) - best) <= 1.0e-9 * std::max(1.0, best))
    contour.phase = coarse;
}

Point morph_collapse_point(const MorphContourTrack& track,
                           const std::vector<Rect>& frames, std::size_t stop) {
  std::optional<std::size_t> before, after;
  for (std::size_t i = stop; i-- > 0;) if (track.stops[i]) { before = i; break; }
  for (std::size_t i = stop + 1; i < frames.size(); ++i) if (track.stops[i]) { after = i; break; }
  const auto center = [&](std::size_t index) {
    const auto bounds = track.stops[index]->bounds;
    const auto source = frames[index];
    return Point{source.width > 1.0e-9 ? (bounds.x + bounds.width * .5 - source.x) / source.width : .5,
                 source.height > 1.0e-9 ? (bounds.y + bounds.height * .5 - source.y) / source.height : .5};
  };
  const Point relative = before && after ? mix(center(*before), center(*after), double(stop - *before) / (*after - *before))
      : center(before ? *before : *after);
  const auto bounds = frames[stop];
  return {bounds.x + relative.x * bounds.width, bounds.y + relative.y * bounds.height};
}

void morph_path_bounds(CanonicalPath& path) {
  bool first = true;
  Point previous{};
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::move) {
      previous = element.points[0];
      include(previous, path.bounds, first);
    } else if (element.verb == PathVerb::cubic) {
      const Cubic cubic{previous, element.points[0], element.points[1], element.points[2]};
      include(cubic.end, path.bounds, first);
      include_extrema(cubic, true, path.bounds, first);
      include_extrema(cubic, false, path.bounds, first);
      previous = cubic.end;
    }
  }
}

}  // namespace

std::vector<CanonicalPath> compile_morph_paths(
    const std::vector<CanonicalPath>& sources,
    const std::vector<AffineTransform>& transforms, std::string& diagnostic, bool spatial_fields, bool bridges) {
  const auto fail = [&](std::string message) {
    diagnostic = std::move(message);
    return std::vector<CanonicalPath>{};
  };
  if (sources.size() < 2 || sources.size() != transforms.size())
    return fail("Morph requires two or more vector sources");
  constexpr std::size_t element_budget = 200000;
  std::size_t input_elements{};
  for (const auto& source : sources) input_elements += source.elements.size();
  if (input_elements > element_budget) return fail("Morph exceeds its contour budget");
  std::vector<MorphContourTrack> tracks;
  for (std::size_t stop = 0; stop < sources.size(); ++stop) {
    if (sources[stop].elements.empty()) continue; // Unmatched painted group member.
    auto contours = blend_contours(sources[stop]);
    if (!contours) return fail("Morph sources must contain non-empty vector contours");
    std::size_t offset{};
    std::vector<int> roles;
    const auto shape = morph_contour_shape(*contours);
    for (auto& contour : *contours) {
      for (std::size_t e = 0; e < contour.elements.size(); ++e) {
        for (const auto& member : sources[stop].selections)
          if (e + offset >= member.first && e + offset < member.end)
            contour.selections.push_back({member.selection, e, e + 1});
      }
      offset += contour.elements.size();
      roles.push_back(morph_contour_role(roles.size(), *contours, shape));
    }
    const auto parents = morph_contour_parents(*contours, roles, shape);
    std::vector<std::size_t> order, depths(contours->size());
    std::vector<std::optional<std::size_t>> resolved(contours->size());
    for (std::size_t contour = 0; contour < contours->size(); ++contour) {
      order.push_back(contour);
      for (auto parent = parents[contour]; parent; parent = parents[*parent]) ++depths[contour];
    }
    std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return depths[a] < depths[b]; });
    std::size_t matching_work{};
    // Match containers before their contents. A counter can only belong to the
    // same outer-contour track across stops, even if another letter is closer.
    for (std::size_t begin = 0; begin < order.size();) {
      auto end = begin + 1;
      while (end < order.size() && depths[order[end]] == depths[order[begin]]) ++end;
      struct Match { double score; std::size_t track, contour; };
      std::vector<Match> matches;
      for (std::size_t track = 0; track < tracks.size(); ++track) {
        if (tracks[track].stops[stop]) continue;
        for (std::size_t previous = stop; previous-- > 0;) {
          if (!tracks[track].stops[previous]) continue;
          const auto parent = tracks[track].parent;
          const auto before_frame = parent ? tracks[*parent].stops[previous]->bounds : sources[previous].bounds;
          for (auto position = begin; position < end; ++position) {
            if (++matching_work > element_budget) return fail("Morph exceeds its contour matching budget");
            const auto contour = order[position];
            const auto target_parent = parents[contour] ? resolved[*parents[contour]] : std::nullopt;
            if (roles[contour] != tracks[track].role || parent != target_parent) continue;
            const auto after_frame = parent ? tracks[*parent].stops[stop]->bounds : sources[stop].bounds;
            const auto score = morph_local_match_cost(tracks[track].stops[previous]->bounds, before_frame,
                                                      (*contours)[contour].bounds, after_frame);
            if (score <= 1.0) matches.push_back({score, track, contour});
          }
          break;
        }
      }
      std::stable_sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) { return a.score < b.score; });
      for (const auto& match : matches) {
        if (resolved[match.contour] || tracks[match.track].stops[stop]) continue;
        tracks[match.track].stops[stop] = std::move((*contours)[match.contour]);
        resolved[match.contour] = match.track;
      }
      for (auto position = begin; position < end; ++position) {
        const auto contour = order[position];
        if (resolved[contour]) continue;
        const auto parent = parents[contour] ? resolved[*parents[contour]] : std::nullopt;
        resolved[contour] = tracks.size();
        tracks.push_back({roles[contour], parent, std::vector<std::optional<CanonicalPath>>(sources.size())});
        tracks.back().stops[stop] = std::move((*contours)[contour]);
      }
      begin = end;
    }
  }
  if (tracks.empty()) return fail("Morph sources have no contours");
  std::vector<Rect> source_frames;
  for (const auto& source : sources) source_frames.push_back(source.bounds);
  const auto emit = [&](const std::vector<MorphContourTrack>& tracks) -> std::optional<std::vector<CanonicalPath>> {
  std::vector<CanonicalPath> output(sources.size());
  std::size_t output_elements{};
  std::vector<std::vector<Rect>> contour_bounds;
  contour_bounds.reserve(tracks.size());
  for (const auto& track : tracks) {
    // Parent tracks precede their children. Missing counters collapse in their
    // letter's frame; when that letter disappears they collapse with it.
    const auto& frames = track.parent ? contour_bounds[*track.parent] : source_frames;
    auto& bounds = contour_bounds.emplace_back(sources.size());
    for (std::size_t stop = 0; stop < sources.size(); ++stop) {
      if (track.stops[stop]) bounds[stop] = track.stops[stop]->bounds;
      else {
        const auto center = morph_collapse_point(track, frames, stop);
        bounds[stop] = {center.x, center.y, 0, 0};
      }
    }
    std::vector<MorphMeasuredContour> measured(sources.size());
    std::vector<double> schedule;
    const int divisions = spatial_fields ? 64 : 16;
    for (int i = 0; i <= divisions; ++i) schedule.push_back(double(i) / divisions);
    std::optional<std::size_t> reference;
    for (std::size_t stop = 0; stop < sources.size(); ++stop) {
      if (!track.stops[stop]) continue;
      const auto& path = *track.stops[stop];
      const auto contour = *cubics(path);
      const bool reverse = contour.closed && contour_area(path) * track.role < 0;
      auto& current = measured[stop];
      current.curve = aligned(contour, 0, reverse);
      current.knots = morph_measure(current.curve);
      for (std::size_t i = 0; i < contour.segments.size(); ++i) {
        const auto original = reverse ? contour.segments.size() - 1 - i : i;
        current.elements.push_back(std::min(path.elements.size() - 1, original + 1));
      }
      if (reference) morph_align(current, path.bounds, measured[*reference], track.stops[*reference]->bounds, track.oriented);
      // Only original cubic boundaries (including corners) join the output
      // schedule. Measurement knots need no emitted geometry or Field samples.
      for (std::size_t segment = 0; segment < current.curve.segments.size(); ++segment)
        schedule.push_back(current.curve.closed ? morph_wrapped(current.knots[segment * 8] - current.phase)
                                               : current.knots[segment * 8]);
      reference = stop;
    }
    std::ranges::sort(schedule);
    schedule.erase(std::unique(schedule.begin(), schedule.end(), [](double a, double b) {
      return std::abs(a - b) < 1.0e-12;
    }), schedule.end());
    output_elements += (schedule.size() + 1) * sources.size();
    if (output_elements > element_budget) return std::nullopt;
    for (std::size_t stop = 0; stop < sources.size(); ++stop) {
      auto& path = output[stop];
      path.fill_rule = FillRule::non_zero;
      const Point center{bounds[stop].x, bounds[stop].y};
      const auto append = [&](Cubic segment, std::size_t original) {
        const auto first = path.elements.size();
        path.elements.push_back({PathVerb::cubic, {{transform_point(transforms[stop], segment.c1),
            transform_point(transforms[stop], segment.c2), transform_point(transforms[stop], segment.end)}}});
        if (track.stops[stop]) inherit_selection(*track.stops[stop], original, path, first);
      };
      const auto first_element = path.elements.size();
      path.elements.push_back({PathVerb::move, {{transform_point(transforms[stop],
          track.stops[stop] ? morph_measured_point(measured[stop], 0) : center), {}, {}}}});
      for (std::size_t i = 1; i < schedule.size(); ++i) {
        if (!track.stops[stop]) { append({center, center, center, center}, 0); continue; }
        const auto& current = measured[stop];
        const double half = (schedule[i] - schedule[i - 1]) * .5;
        const double middle = current.curve.closed ? morph_wrapped(schedule[i - 1] + half + current.phase)
                                                   : schedule[i - 1] + half;
        const auto interval = std::min(current.knots.size() - 2,
            std::size_t(std::upper_bound(current.knots.begin(), current.knots.end(), middle) - current.knots.begin() - 1));
        const auto segment = interval / 8;
        append(cubic_interval(current.curve.segments[segment], morph_parameter(current, segment, middle - half),
                             morph_parameter(current, segment, middle + half)), current.elements[segment]);
      }
      if (track.role != 0) {
        path.elements.back().points[2] = path.elements[first_element].points[0];
        path.elements.push_back({PathVerb::close, {}});
      }
    }
  }
  for (auto& path : output) morph_path_bounds(path);
  return output;
  };
  morph_split_strokes(tracks);
  auto best = emit(tracks);
  if (!best) return fail("Morph exceeds its correspondence budget");
  // Contours missing from some stops are bridged only when that lowers the crossings
  // of the sampled in-betweens without making the outline travel more than a
  // quarter further; otherwise they grow from a point. All of them together are
  // tried first (an 8 improves only once both counters open), then one at a time
  // for the first few. Large inputs keep growing from points.
  constexpr std::size_t bridge_elements = 20000, bridge_attempts = 8;
  std::vector<std::size_t> candidates;
  for (std::size_t index = 0; index < tracks.size(); ++index)
    if (tracks[index].role != 0 && std::ranges::any_of(tracks[index].stops, [](const auto& stop) { return !stop; }))
      candidates.push_back(index);
  std::size_t compiled_elements{};
  for (const auto& path : *best) compiled_elements += path.elements.size();
  if (!bridges || candidates.empty() || compiled_elements > bridge_elements) return std::move(*best);
  std::size_t best_crossings = morph_crossings(*best);
  const double travel_limit = 1.25 * morph_travel(*best);
  const auto attempt = [&](const std::vector<bool>& allowed) {
    if (best_crossings == 0) return false;
    auto bridged = tracks;
    morph_bridge_unmatched(bridged, sources, allowed);
    auto trial = emit(bridged);
    if (!trial) return false;
    const auto crossings = morph_crossings(*trial);
    if (crossings >= best_crossings || morph_travel(*trial) > travel_limit) return false;
    best_crossings = crossings;
    best = std::move(trial);
    return true;
  };
  std::vector<bool> allowed(tracks.size());
  for (const auto index : candidates) allowed[index] = true;
  if (candidates.size() > 1 && attempt(allowed)) return std::move(*best);
  allowed.assign(tracks.size(), false);
  for (std::size_t attempt_index = 0; attempt_index < std::min(candidates.size(), bridge_attempts); ++attempt_index) {
    allowed[candidates[attempt_index]] = true;
    if (!attempt(allowed)) allowed[candidates[attempt_index]] = false;
  }
  return std::move(*best);
}

std::shared_ptr<const CanonicalPath> sample_morph_paths(
    const std::vector<CanonicalPath>& stops, double progress,
    const std::function<FieldLayerResult(Point, std::size_t)>& field) {
  CanonicalPath output = stops.front();
  output.point_anchors.clear();
  output.cubic_sources.clear();
  for (std::size_t e = 0; e < output.elements.size(); ++e) {
    auto& element = output.elements[e];
    const auto count = element.verb == PathVerb::cubic ? 3U : element.verb == PathVerb::move ? 1U : 0U;
    for (std::size_t p = 0; p < count; ++p) {
      const auto reference = stops.front().elements[e].points[p];
      const auto local = field ? field(reference, e) : FieldLayerResult{progress};
      const double position = std::clamp(local.value, 0.0, 1.0) * (stops.size() - 1);
      const auto index = std::min(stops.size() - 2, std::size_t(position));
      const auto point = mix(stops[index].elements[e].points[p], stops[index + 1].elements[e].points[p], position - index);
      element.points[p] = mix(reference, point, local.mask_weight());
    }
  }
  // Identical coordinates at a closed seam must also share the same Field sample.
  Point start{};
  for (std::size_t e = 0; e < output.elements.size(); ++e) {
    if (output.elements[e].verb == PathVerb::move) start = output.elements[e].points[0];
    if (output.elements[e].verb == PathVerb::close && e > 0) output.elements[e - 1].points[2] = start;
  }
  morph_path_bounds(output);
  return std::make_shared<const CanonicalPath>(std::move(output));
}
