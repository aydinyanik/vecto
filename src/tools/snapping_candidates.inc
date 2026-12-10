void SnappingService::rebuild(const Document& document, const EvaluatedScene& scene,
                              std::vector<Guide> guides) {
  points_.clear();
  curves_.clear();
  bones_.clear();
  directions_.clear();
  bounds_.clear();
  artboard_bounds_.clear();
  guides_ = std::move(guides);
  layout_guides_.clear();
  planes_.clear(); source_planes_.clear(); plane_bounds_.clear();
  std::size_t ordinal{};
  LayoutEvaluationScope allocation_scope(document);
#include "snapping_perspective_candidates.inc"

  for (const auto& group : document.groups()) {
    if (!group.layout || !document.effective_visibility(group.id)) continue;
    const auto world = document.world_matrix(group.id);
    if (!world || !inverse(*world)) continue;
    std::vector<Uuid> ancestors;
    for (auto parent = document.parent_of(group.id); parent; parent = document.parent_of(*parent))
      ancestors.push_back(*parent);
    const auto append = [&](Rect rect) {
      const std::array<Point, 4> corners{{{rect.x, rect.y}, {rect.x + rect.width, rect.y},
          {rect.x + rect.width, rect.y + rect.height}, {rect.x, rect.y + rect.height}}};
      LayoutGuideCandidate guide;
      guide.owner = group.id;
      guide.ancestors = ancestors;
      for (std::size_t i = 0; i < corners.size(); ++i)
        guide.corners[i] = transform_point(*world, corners[i]);
      layout_guides_.push_back(std::move(guide));
    };
    const auto layout = evaluate_layout(document, group.id);
    append(layout.frame);
    append(layout.content_frame);
    for (const auto& item : layout.items) append(item.slot);
  }

  for (const auto& path : document.paths()) {
    if (!document.effective_visibility(path.id) ||
        document.effective_lock(path.id, LockScope::selection)) continue;
    const auto world = document.world_matrix(path.id);
    if (!world || !inverse(*world)) continue;
    const auto mapping = perspective_object_mapping(document, path.id);
    if (!mapping) continue;
    const bool projected = perspective_ancestor(document, path.id, PerspectiveRole::plane).has_value();
    const auto plane = perspective_ancestor(document, path.id, PerspectiveRole::plane);
    if (plane) source_planes_[path.id.text()] = *plane;
    for (const auto& contour : path.contours) {
      for (const auto& anchor : contour.anchors) {
        if (plane) source_planes_[anchor.id.text()] = *plane;
        const auto mapped = mapping->map(anchor.position);
        if (!mapped || !mapping->in_front(anchor.position)) continue;
        points_.push_back({*mapped,
                           SnapClass::curve_anchor, anchor.id, path.id, ordinal++});
        const Point anchor_world = *mapped;
        if (anchor.incoming) {
          const Point direction = normalize(mapping->differential(anchor.position, *anchor.incoming).value_or(Point{}));
          if (length(direction) > 0.0)
            directions_.push_back({anchor_world, direction, anchor.id, path.id, ordinal++});
        }
        if (anchor.outgoing) {
          const Point direction = normalize(mapping->differential(anchor.position, *anchor.outgoing).value_or(Point{}));
          if (length(direction) > 0.0)
            directions_.push_back({anchor_world, direction, anchor.id, path.id, ordinal++});
        }
      }
      for (std::size_t index = 0; index < contour.segments.size(); ++index) {
        if (projected) break; // Rational curves are supplied by adaptive evaluated geometry below.
        const auto& start = contour.anchors[index];
        const auto& end = contour.anchors[(index + 1) % contour.anchors.size()];
        const Point local_p1 = start.outgoing
            ? add(start.position, *start.outgoing) : start.position;
        const Point local_p2 = end.incoming
            ? add(end.position, *end.incoming) : end.position;
        CurveCandidate curve;
        curve.p0 = transform_point(*world, start.position);
        curve.p1 = transform_point(*world, local_p1);
        curve.p2 = transform_point(*world, local_p2);
        curve.p3 = transform_point(*world, end.position);
        curve.cubic = start.outgoing.has_value() || end.incoming.has_value();
        curve.owner = path.id;
        curve.segment = contour.segments[index];
        curve.ordinal = ordinal++;
        curves_.push_back(curve);
        points_.push_back({cubic_point(curve.p0, curve.p1, curve.p2, curve.p3, 0.5),
                           SnapClass::curve_midpoint, curve.segment, path.id, ordinal++});
        if (curve.cubic) {
          auto roots = extrema_parameters(curve.p0.x, curve.p1.x, curve.p2.x, curve.p3.x);
          const auto y_roots = extrema_parameters(curve.p0.y, curve.p1.y,
                                                  curve.p2.y, curve.p3.y);
          roots.insert(roots.end(), y_roots.begin(), y_roots.end());
          std::ranges::sort(roots);
          roots.erase(std::unique(roots.begin(), roots.end(), [](double a, double b) {
            return std::abs(a - b) <= 1.0e-12;
          }), roots.end());
          for (double t : roots)
            points_.push_back({cubic_point(curve.p0, curve.p1, curve.p2, curve.p3, t),
                               SnapClass::curve_extremum, curve.segment, path.id, ordinal++});
        }
      }
    }
  }

  // Positional curve capture follows visible evaluated geometry, including
  // primitives, rounded paths and procedural output, not just authored Paths.
  // Keep authored segment IDs for source editing, but replace their curve
  // geometry when that owner has a visible evaluated representation.
  std::unordered_map<std::string, bool> evaluated_owners;
  for (const auto& item : scene.items)
    if (item.path && item.paint_visible) evaluated_owners.emplace(item.owner.text(), true);
  std::erase_if(curves_, [&](const CurveCandidate& curve) {
    return evaluated_owners.contains(curve.owner.text());
  });
  for (const auto& item : scene.items) {
    if (!item.path || !item.paint_visible ||
        !document.effective_visibility(item.owner) ||
        document.effective_lock(item.owner, LockScope::selection)) continue;
    Point current{}, start{};
    const auto append = [&](Point p0, Point p1, Point p2, Point p3, bool cubic) {
      CurveCandidate curve{transform_point(item.world_matrix, p0),
          transform_point(item.world_matrix, p1),
          transform_point(item.world_matrix, p2),
          transform_point(item.world_matrix, p3), cubic, item.owner,
          item.source.text().empty() ? item.owner : item.source, ordinal++};
      curves_.push_back(curve);
      points_.push_back({curve.p0, SnapClass::curve_anchor,
          curve.segment, curve.owner, ordinal++});
      points_.push_back({curve.p3, SnapClass::curve_anchor,
          curve.segment, curve.owner, ordinal++});
      points_.push_back({cubic_point(curve.p0, curve.p1, curve.p2, curve.p3, 0.5),
          SnapClass::curve_midpoint, curve.segment, curve.owner, ordinal++});
    };
    for (const auto& element : item.path->elements) {
      switch (element.verb) {
        case PathVerb::move:
          current = start = element.points[0];
          break;
        case PathVerb::line:
          append(current, current, element.points[0], element.points[0], false);
          current = element.points[0];
          break;
        case PathVerb::quadratic: {
          const auto control = element.points[0];
          const auto end = element.points[1];
          append(current, add(current, mul(sub(control, current), 2.0 / 3.0)),
              add(end, mul(sub(control, end), 2.0 / 3.0)), end, true);
          current = end;
          break;
        }
        case PathVerb::cubic:
          append(current, element.points[0], element.points[1], element.points[2], true);
          current = element.points[2];
          break;
        case PathVerb::close:
          if (current != start) append(current, current, start, start, false);
          current = start;
          break;
      }
    }
  }

  std::unordered_map<std::string, Rect> owner_bounds;
  for (const auto& item : scene.items) {
    if (!document.effective_visibility(item.owner) ||
        document.effective_lock(item.owner, LockScope::selection)) continue;
    auto found = owner_bounds.find(item.owner.text());
    if (found == owner_bounds.end())
      owner_bounds.emplace(item.owner.text(), item.transformed_bounds);
    else found->second = united_nonempty(found->second, item.transformed_bounds);
  }
  for (const auto& [id, bounds] : owner_bounds) {
    const Uuid owner{id};
    bounds_.push_back({bounds, owner});
    const double cx = bounds.x + bounds.width * 0.5;
    const double cy = bounds.y + bounds.height * 0.5;
    const std::array<Point, 9> locations{{
        {bounds.x, bounds.y}, {cx, bounds.y}, {bounds.x + bounds.width, bounds.y},
        {bounds.x, cy}, {cx, cy}, {bounds.x + bounds.width, cy},
        {bounds.x, bounds.y + bounds.height}, {cx, bounds.y + bounds.height},
        {bounds.x + bounds.width, bounds.y + bounds.height}}};
    for (std::size_t index = 0; index < locations.size(); ++index)
      points_.push_back({locations[index], index == 4 ? SnapClass::object_center
                                                      : SnapClass::object_bound,
                         owner, owner, ordinal++});
  }
  for (const auto& item : scene.items) {
    if (!item.text_layout || item.text_layout->lines.empty()) continue;
    for (const auto& line : item.text_layout->lines) {
      const double left = item.text_layout->layout_bounds.x;
      const double right = left + line.width;
      for (double x : {left, (left + right) * 0.5, right}) {
        const auto id = item.source.text().empty() ? item.owner : item.source;
        const auto point = perspective_local_to_world(document, id, {x, line.baseline});
        if (point) points_.push_back({*point, SnapClass::text_baseline, id, item.owner, ordinal++});
      }
    }
  }

  // Pattern lattice: each nearby cell's edges, corners and centre, plus copies of
  // member points and curves from the eight neighbouring cells, so artwork can be
  // joined across tile edges. Copies keep their source identity, so a moving
  // object never snaps to its own wrapped copy.
  for (const auto& group : document.groups()) {
    if (!group.pattern || !group.enabled || !document.effective_visibility(group.id)) continue;
    const auto world = document.world_matrix(group.id);
    if (!world) continue;
    const auto& pattern = *group.pattern;
    const auto basis = pattern_lattice_basis(pattern);
    std::vector<Uuid> ancestors;
    for (auto parent = document.parent_of(group.id); parent; parent = document.parent_of(*parent))
      ancestors.push_back(*parent);
    const auto member = [&](const std::optional<Uuid>& id) {
      if (!id || *id == group.id) return false;
      for (auto cursor = document.parent_of(*id); cursor; cursor = document.parent_of(*cursor))
        if (*cursor == group.id) return true;
      return false;
    };
    const auto point_count = points_.size(), curve_count = curves_.size();
    const auto origin = transform_point(*world, {});
    for (int j = -1; j <= 1; ++j)
      for (int i = -1; i <= 1; ++i) {
        const Point local{i * basis.a.x + j * basis.b.x, i * basis.a.y + j * basis.b.y};
        const double x = local.x - pattern.width * 0.5, y = local.y - pattern.height * 0.5;
        const std::array<Point, 4> corners{{{x, y}, {x + pattern.width, y},
            {x + pattern.width, y + pattern.height}, {x, y + pattern.height}}};
        LayoutGuideCandidate guide;
        guide.owner = group.id;
        guide.ancestors = ancestors;
        for (std::size_t k = 0; k < corners.size(); ++k) guide.corners[k] = transform_point(*world, corners[k]);
        layout_guides_.push_back(std::move(guide));
        const auto center = transform_point(*world, local);
        points_.push_back({center, SnapClass::object_center, group.id, group.id, ordinal++});
        if (!i && !j) continue;
        const Point shift{center.x - origin.x, center.y - origin.y};
        const auto moved = [&](Point p) { return Point{p.x + shift.x, p.y + shift.y}; };
        for (std::size_t n = 0; n < point_count; ++n) {
          if (!member(points_[n].owner)) continue;
          auto copy = points_[n];
          copy.world = moved(copy.world); copy.ordinal = ordinal++;
          points_.push_back(std::move(copy));
        }
        for (std::size_t n = 0; n < curve_count; ++n) {
          if (!member(curves_[n].owner)) continue;
          auto copy = curves_[n];
          copy.p0 = moved(copy.p0); copy.p1 = moved(copy.p1); copy.p2 = moved(copy.p2); copy.p3 = moved(copy.p3);
          copy.ordinal = ordinal++;
          curves_.push_back(std::move(copy));
        }
      }
  }

  for (const auto& board : scene.artboards) {
    artboard_bounds_.push_back({board.world_bounds, board.id});
    const auto& bounds = board.world_bounds;
    const double cx = bounds.x + bounds.width * 0.5;
    const double cy = bounds.y + bounds.height * 0.5;
    const std::array<Point, 9> locations{{
        {bounds.x, bounds.y}, {cx, bounds.y}, {bounds.x + bounds.width, bounds.y},
        {bounds.x, cy}, {cx, cy}, {bounds.x + bounds.width, cy},
        {bounds.x, bounds.y + bounds.height}, {cx, bounds.y + bounds.height},
        {bounds.x + bounds.width, bounds.y + bounds.height}}};
    for (Point point : locations)
      points_.push_back({point, SnapClass::artboard, board.id, board.id, ordinal++});
  }
  // Bones as shown (posed): their joints and the line between them.
  for (const auto& group : document.groups()) {
    if (!group.bone || !document.effective_visibility(group.id) ||
        document.effective_lock(group.id, LockScope::selection)) continue;
    const auto world = document.world_matrix(group.id);
    if (!world) continue;
    const Point base = transform_point(*world, {});
    const Point tip = transform_point(*world, {group.bone->length * group.bone->stretch, 0});
    points_.push_back({base, SnapClass::joint, group.id, group.id, ordinal++});
    points_.push_back({tip, SnapClass::joint, group.id, group.id, ordinal++});
    bones_.push_back({base, tip, group.id, ordinal++});
  }
  std::ranges::sort(points_, {}, [](const PointCandidate& value) {
    return value.world.x;
  });
  std::ranges::sort(directions_, {}, [](const DirectionCandidate& value) {
    return value.world.x;
  });
  curve_bounds_.clear();
  curve_bounds_.reserve(curves_.size());
  for (const auto& curve : curves_)
    curve_bounds_.push_back({std::min({curve.p0.x, curve.p1.x, curve.p2.x, curve.p3.x}),
                             std::min({curve.p0.y, curve.p1.y, curve.p2.y, curve.p3.y}),
                             std::max({curve.p0.x, curve.p1.x, curve.p2.x, curve.p3.x}),
                             std::max({curve.p0.y, curve.p1.y, curve.p2.y, curve.p3.y})});
}
