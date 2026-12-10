// Contours stay separate: glyph counters and disconnected shapes must never be
// joined by an artificial segment. Correspondence is disposable evaluated data.
std::optional<std::vector<CanonicalPath>> blend_contours(const CanonicalPath& path) {
  std::vector<CanonicalPath> result;
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::move) {
      result.emplace_back();
      result.back().fill_rule = path.fill_rule;
    }
    if (result.empty()) return std::nullopt;
    result.back().elements.push_back(element);
  }
  if (result.empty()) return std::nullopt;
  for (auto& contour : result) {
    const auto normalized = cubics(contour);
    if (!normalized) return std::nullopt;
    bool first = true;
    for (const auto& segment : normalized->segments) {
      include(segment.start, contour.bounds, first);
      include(segment.end, contour.bounds, first);
      include_extrema(segment, true, contour.bounds, first);
      include_extrema(segment, false, contour.bounds, first);
    }
  }
  return result;
}

bool compound_blend(const CanonicalPath& a, const CanonicalPath& b) {
  const auto moves = [](const CanonicalPath& path) {
    return std::ranges::count(path.elements, PathVerb::move, &PathElement::verb);
  };
  const auto closed = [](const CanonicalPath& path) {
    return std::ranges::any_of(path.elements,
        [](const auto& element) { return element.verb == PathVerb::close; });
  };
  return moves(a) > 1 || moves(b) > 1 || closed(a) != closed(b);
}

double contour_area(const CanonicalPath& path) {
  const auto contour = cubics(path);
  if (!contour || !contour->closed) return 0.0;
  double area{};
  Point previous = contour->segments.front().start;
  const auto samples = contour->segments.size() * 8;
  for (std::size_t index = 1; index <= samples; ++index) {
    const auto point = sample_contour(*contour, double(index) / double(samples));
    area += previous.x * point.y - point.x * previous.y;
    previous = point;
  }
  return area;
}

CanonicalPath collapsed_contour(CanonicalPath path, Rect target) {
  const Point center{target.x + target.width * 0.5,
                     target.y + target.height * 0.5};
  for (auto& element : path.elements)
    for (auto& point : element.points) point = center;
  path.bounds = {center.x, center.y, 0.0, 0.0};
  return path;
}

std::shared_ptr<const CanonicalPath> interpolate_compound_blend(
    const CanonicalPath& source_a, const CanonicalPath& source_b, double t,
    bool reverse_a, bool reverse_b, std::string* diagnostic) {
  const auto left = blend_contours(source_a), right = blend_contours(source_b);
  if (!left || !right) {
    if (diagnostic) *diagnostic = "Blend sources must contain non-empty vector contours";
    return {};
  }
  if (t == 0.0) return std::make_shared<const CanonicalPath>(source_a);
  if (t == 1.0) return std::make_shared<const CanonicalPath>(source_b);
  // Each contour's sampled area once: winding, roles and reversals all read it.
  const auto areas_of = [](const std::vector<CanonicalPath>& contours) {
    std::vector<double> areas;
    areas.reserve(contours.size());
    for (const auto& contour : contours) areas.push_back(contour_area(contour));
    return areas;
  };
  const auto left_areas = areas_of(*left), right_areas = areas_of(*right);
  const auto winding = [](const std::vector<double>& areas) {
    double largest{};
    for (const double area : areas)
      if (std::abs(area) > std::abs(largest)) largest = area;
    return largest < 0.0 ? -1.0 : 1.0;
  };
  const double left_winding = winding(left_areas), right_winding = winding(right_areas);
  const auto role = [](const CanonicalPath& path, double area, double direction,
                       const std::vector<CanonicalPath>& contours) {
    if (!cubics(path)->closed) return 0;
    if (path.fill_rule == FillRule::even_odd) {
      std::size_t depth{};
      const auto point = path.elements.front().points[0];
      const auto inside_bounds = [&](Rect bounds) {
        return point.x >= bounds.x - 1.0e-9 && point.y >= bounds.y - 1.0e-9 &&
               point.x <= bounds.x + bounds.width + 1.0e-9 && point.y <= bounds.y + bounds.height + 1.0e-9;
      };
      for (const auto& other : contours)
        if (&path != &other && inside_bounds(other.bounds) && cubics(other)->closed && point_in_path(other, point))
          ++depth;
      return depth % 2 == 0 ? 1 : -1;
    }
    return area * direction < 0.0 ? -1 : 1;
  };
  // Each contour's role once: matching compares them pairwise.
  const auto roles_of = [&](const std::vector<CanonicalPath>& contours, const std::vector<double>& areas,
                            double direction) {
    std::vector<int> roles;
    roles.reserve(contours.size());
    for (std::size_t index = 0; index < contours.size(); ++index)
      roles.push_back(role(contours[index], areas[index], direction, contours));
    return roles;
  };
  const auto left_roles = roles_of(*left, left_areas, left_winding);
  const auto right_roles = roles_of(*right, right_areas, right_winding);
  CanonicalPath output;
  output.fill_rule = FillRule::non_zero;
  bool first = true;
  std::vector<bool> used(right->size());
  const auto append = [&](const CanonicalPath* a, const CanonicalPath* b) {
    const auto collapsed_a = a ? CanonicalPath{} : collapsed_contour(*b, source_a.bounds);
    const auto collapsed_b = b ? CanonicalPath{} : collapsed_contour(*a, source_b.bounds);
    const auto& from = a ? *a : collapsed_a;
    const auto& to = b ? *b : collapsed_b;
    auto ca = *cubics(from), cb = *cubics(to);
    // Normalize winding by contour role, including unmatched counters and
    // even-odd paths, before applying the user's whole-source reversal.
    const auto left_index = a ? std::size_t(a - left->data()) : std::size_t{};
    const auto right_index = b ? std::size_t(b - right->data()) : std::size_t{};
    const auto contour_role = a ? left_roles[left_index] : right_roles[right_index];
    const bool desired_negative = left_winding * contour_role < 0.0;
    const bool ra = reverse_a ^ (a && ca.closed &&
        (left_areas[left_index] < 0.0) != desired_negative);
    const bool rb = reverse_b ^ (b && cb.closed &&
        (right_areas[right_index] < 0.0) != desired_negative);
    std::size_t start{};
    double best = std::numeric_limits<double>::infinity();
    if (a && b && ca.closed) {
      // The left contour's alignment does not depend on the candidate start.
      const auto reference = aligned(ca, 0, ra);
      for (std::size_t index = 0; index < cb.segments.size(); ++index) {
        const double score = correspondence_score(reference, aligned(cb, index, rb));
        if (score < best) { best = score; start = index; }
      }
    }
    auto path = interpolate_blend_paths(from, to, t, 0, start,
                                        ra, rb, diagnostic);
    if (!path) return false;
    output.elements.insert(output.elements.end(), path->elements.begin(), path->elements.end());
    include({path->bounds.x, path->bounds.y}, output.bounds, first);
    include({path->bounds.x + path->bounds.width, path->bounds.y + path->bounds.height},
            output.bounds, first);
    return true;
  };
  for (std::size_t left_index = 0; left_index < left->size(); ++left_index) {
    const auto& a = (*left)[left_index];
    std::size_t match = right->size();
    for (std::size_t index = 0; index < right->size(); ++index)
      if (!used[index] && left_roles[left_index] == right_roles[index]) {
        match = index;
        break;
      }
    if (!append(&a, match < right->size() ? &(*right)[match] : nullptr)) return {};
    if (match < right->size()) used[match] = true;
  }
  for (std::size_t index = 0; index < right->size(); ++index)
    if (!used[index] && !append(nullptr, &(*right)[index])) return {};
  if (diagnostic) diagnostic->clear();
  return std::make_shared<const CanonicalPath>(std::move(output));
}
