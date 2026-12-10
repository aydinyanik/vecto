#include "vecto/core/shape_builder.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/point_population.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

struct BoundarySegment final {
  Point start;
  Point end;
  std::vector<double> splits{0.0, 1.0};
};
struct Vertex final { Point point; std::vector<std::size_t> outgoing; };
struct Edge final { std::size_t first{}; std::size_t second{}; };
struct Candidate final { ShapeBuilderSource source; const DrawItem* item{}; };

Point subtract(Point left, Point right) noexcept {
  return {left.x - right.x, left.y - right.y};
}
Point midpoint(Point left, Point right) noexcept {
  return {(left.x + right.x) * 0.5, (left.y + right.y) * 0.5};
}
double cross(Point left, Point right) noexcept {
  return left.x * right.y - left.y * right.x;
}
double squared_distance_to_line(Point point, Point first, Point last) noexcept {
  const Point edge = subtract(last, first);
  const Point offset = subtract(point, first);
  const double denominator = edge.x * edge.x + edge.y * edge.y;
  const double t = denominator > 0.0
      ? std::clamp((offset.x * edge.x + offset.y * edge.y) / denominator, 0.0, 1.0)
      : 0.0;
  const double dx = offset.x - t * edge.x;
  const double dy = offset.y - t * edge.y;
  return dx * dx + dy * dy;
}

void flatten_cubic(Point p0, Point p1, Point p2, Point p3,
                   std::vector<Point>& output, double tolerance, int depth = 0) {
  const double tolerance_squared = tolerance * tolerance;
  if (depth >= 16 || (squared_distance_to_line(p1, p0, p3) <= tolerance_squared &&
                      squared_distance_to_line(p2, p0, p3) <= tolerance_squared)) {
    output.push_back(p3);
    return;
  }
  const Point p01 = midpoint(p0, p1), p12 = midpoint(p1, p2);
  const Point p23 = midpoint(p2, p3), p012 = midpoint(p01, p12);
  const Point p123 = midpoint(p12, p23), p0123 = midpoint(p012, p123);
  flatten_cubic(p0, p01, p012, p0123, output, tolerance, depth + 1);
  flatten_cubic(p0123, p123, p23, p3, output, tolerance, depth + 1);
}

std::vector<BoundarySegment> flattened_segments(const CanonicalPath& path, double tolerance = .25) {
  std::vector<BoundarySegment> result;
  Point current{}, origin{};
  bool active{};
  const auto append = [&](Point first, Point last) {
    if (first != last) result.push_back({first, last});
  };
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case PathVerb::move:
        current = origin = element.points[0]; active = true; break;
      case PathVerb::line:
        if (active) append(current, element.points[0]);
        current = element.points[0]; break;
      case PathVerb::quadratic: {
        if (!active) break;
        const Point control1{current.x + (element.points[0].x - current.x) * 2.0 / 3.0,
                             current.y + (element.points[0].y - current.y) * 2.0 / 3.0};
        const Point control2{element.points[1].x +
                                 (element.points[0].x - element.points[1].x) * 2.0 / 3.0,
                             element.points[1].y +
                                 (element.points[0].y - element.points[1].y) * 2.0 / 3.0};
        std::vector<Point> points{current};
        flatten_cubic(current, control1, control2, element.points[1], points, tolerance);
        for (std::size_t index = 1; index < points.size(); ++index)
          append(points[index - 1], points[index]);
        current = element.points[1];
        break;
      }
      case PathVerb::cubic: {
        if (!active) break;
        std::vector<Point> points{current};
        flatten_cubic(current, element.points[0], element.points[1],
                      element.points[2], points, tolerance);
        for (std::size_t index = 1; index < points.size(); ++index)
          append(points[index - 1], points[index]);
        current = element.points[2];
        break;
      }
      case PathVerb::close:
        if (active) append(current, origin);
        current = origin;
        break;
    }
  }
  return result;
}

Point point_at(const BoundarySegment& segment, double amount) noexcept {
  return {segment.start.x + (segment.end.x - segment.start.x) * amount,
          segment.start.y + (segment.end.y - segment.start.y) * amount};
}
double parameter_on_segment(const BoundarySegment& segment, Point point) noexcept {
  const double dx = segment.end.x - segment.start.x;
  const double dy = segment.end.y - segment.start.y;
  return std::abs(dx) >= std::abs(dy) ? (point.x - segment.start.x) / dx
                                      : (point.y - segment.start.y) / dy;
}
bool add_split(BoundarySegment& segment, double amount, double tolerance) {
  if (!is_finite(amount) || amount < -tolerance || amount > 1.0 + tolerance)
    return false;
  const double bounded = std::clamp(amount, 0.0, 1.0);
  if (std::ranges::any_of(segment.splits, [&](double value) {
        return std::abs(value - bounded) <= tolerance;
      })) return false;
  segment.splits.push_back(bounded);
  return true;
}
std::size_t add_intersections(BoundarySegment& first, BoundarySegment& second,
                              double tolerance) {
  const Point first_direction = subtract(first.end, first.start);
  const Point second_direction = subtract(second.end, second.start);
  const Point delta = subtract(second.start, first.start);
  const double determinant = cross(first_direction, second_direction);
  const double scale = std::max({1.0, std::abs(first_direction.x),
      std::abs(first_direction.y), std::abs(second_direction.x),
      std::abs(second_direction.y)});
  if (std::abs(determinant) > tolerance * scale * scale) {
    const double first_amount = cross(delta, second_direction) / determinant;
    const double second_amount = cross(delta, first_direction) / determinant;
    if (first_amount < -tolerance || first_amount > 1.0 + tolerance ||
        second_amount < -tolerance || second_amount > 1.0 + tolerance) return 0;
    // Split both segments; neither split may be skipped.
    const bool first_split = add_split(first, first_amount, tolerance);
    const bool second_split = add_split(second, second_amount, tolerance);
    return first_split || second_split;
  }
  if (std::abs(cross(delta, first_direction)) > tolerance * scale * scale) return 0;
  std::size_t added{};
  for (const Point point : {first.start, first.end}) {
    const double amount = parameter_on_segment(second, point);
    if (amount >= -tolerance && amount <= 1.0 + tolerance) {
      added += add_split(second, amount, tolerance);
      (void)add_split(first, parameter_on_segment(first, point), tolerance);
    }
  }
  for (const Point point : {second.start, second.end}) {
    const double amount = parameter_on_segment(first, point);
    if (amount >= -tolerance && amount <= 1.0 + tolerance) {
      added += add_split(first, amount, tolerance);
      (void)add_split(second, parameter_on_segment(second, point), tolerance);
    }
  }
  return added;
}

// Partners for each segment, ascending, from an x-sweep over padded bounds, so
// callers visit pairs in the same (first, second) order as an all-pairs loop.
// Pads cover every pair add_intersections can split: tolerance-inflated
// endpoints, the near-collinear test's slack (which grows as segments
// shorten), and rounding in the parameter solve. Non-finite input keeps all pairs.
std::vector<std::vector<std::size_t>> intersection_candidates(
    const std::vector<BoundarySegment>& segments, double tolerance) {
  const std::size_t count = segments.size();
  std::vector<std::vector<std::size_t>> partners(count);
  double extent = 1.0, magnitude = 1.0;
  bool finite = true;
  for (const auto& segment : segments) {
    for (const double value : {segment.start.x, segment.start.y, segment.end.x, segment.end.y}) {
      finite = finite && is_finite(value);
      magnitude = std::max(magnitude, std::abs(value));
    }
    extent = std::max({extent, std::abs(segment.end.x - segment.start.x),
                       std::abs(segment.end.y - segment.start.y)});
  }
  if (!finite) {
    for (std::size_t first = 0; first < count; ++first)
      for (std::size_t second = first + 1; second < count; ++second)
        partners[first].push_back(second);
    return partners;
  }
  const double collinear_slack = tolerance * extent * extent;
  const double cushion = 1.0e-5 * magnitude;
  struct Box final { double left, top, right, bottom; };
  std::vector<Box> boxes;
  boxes.reserve(count);
  for (const auto& segment : segments) {
    const double length = std::hypot(segment.end.x - segment.start.x,
                                     segment.end.y - segment.start.y);
    const double pad = length > 0.0
        ? 6.0 * collinear_slack / length + 2.0 * tolerance * extent + cushion
        : std::numeric_limits<double>::infinity();
    boxes.push_back({std::min(segment.start.x, segment.end.x) - pad,
                     std::min(segment.start.y, segment.end.y) - pad,
                     std::max(segment.start.x, segment.end.x) + pad,
                     std::max(segment.start.y, segment.end.y) + pad});
  }
  std::vector<std::size_t> order(count);
  for (std::size_t index = 0; index < count; ++index) order[index] = index;
  std::ranges::stable_sort(order, {}, [&](std::size_t index) { return boxes[index].left; });
  for (std::size_t i = 0; i < count; ++i) {
    const auto& a = boxes[order[i]];
    for (std::size_t j = i + 1; j < count; ++j) {
      const auto& b = boxes[order[j]];
      if (b.left > a.right) break;
      if (b.top > a.bottom || b.bottom < a.top) continue;
      partners[std::min(order[i], order[j])].push_back(std::max(order[i], order[j]));
    }
  }
  for (auto& list : partners) std::ranges::sort(list);
  return partners;
}

struct IndexPairHash final {
  template <typename Integer>
  std::size_t operator()(const std::pair<Integer, Integer>& key) const noexcept {
    const auto first = static_cast<std::uint64_t>(key.first);
    const auto second = static_cast<std::uint64_t>(key.second);
    return static_cast<std::size_t>(first * 0x9E3779B97F4A7C15ULL ^
                                    (second + 0x7F4A7C159E3779B9ULL + (first << 6) + (first >> 2)));
  }
};

double signed_area(const std::vector<Point>& points) noexcept {
  double area{};
  for (std::size_t index = 0; index < points.size(); ++index) {
    const auto& current = points[index];
    const auto& next = points[(index + 1) % points.size()];
    area += current.x * next.y - current.y * next.x;
  }
  return area * 0.5;
}
// One closed walk of the boundary arrangement. Bounded faces have positive area;
// a connected component's outer walk has negative area.
struct FaceWalk final {
  std::vector<Point> points;
  std::size_t component{};
  double area{};
};

// A face loop plus the outer walks of the boundary components nested directly
// inside it. Their opposite orientation leaves those areas outside the face.
std::shared_ptr<const CanonicalPath> face_path(const std::vector<Point>& points,
                                               const std::vector<const FaceWalk*>& holes = {}) {
  auto path = std::make_shared<CanonicalPath>();
  path->elements.reserve(points.size() + 1);
  path->elements.push_back({PathVerb::move, {{points.front(), {}, {}}}});
  double left = points.front().x, right = left, top = points.front().y, bottom = top;
  for (std::size_t index = 1; index < points.size(); ++index) {
    path->elements.push_back({PathVerb::line, {{points[index], {}, {}}}});
    left = std::min(left, points[index].x); right = std::max(right, points[index].x);
    top = std::min(top, points[index].y); bottom = std::max(bottom, points[index].y);
  }
  path->elements.push_back({PathVerb::close, {}});
  for (const auto* hole : holes) {
    path->elements.push_back({PathVerb::move, {{hole->points.front(), {}, {}}}});
    for (std::size_t index = 1; index < hole->points.size(); ++index)
      path->elements.push_back({PathVerb::line, {{hole->points[index], {}, {}}}});
    path->elements.push_back({PathVerb::close, {}});
  }
  path->bounds = {left, top, right - left, bottom - top};
  return path;
}

ShapeBuilderPlanResult arrangement(ShapeBuilderPlan plan, double tolerance = .25) {
  std::vector<BoundarySegment> segments;
  for (const auto& source : plan.sources) {
    auto next = flattened_segments(*source.world_path, tolerance);
    segments.insert(segments.end(), std::make_move_iterator(next.begin()),
                    std::make_move_iterator(next.end()));
  }
  if (segments.empty()) return {{}, "The selected curves do not enclose a Shape Builder region"};
  if (segments.size() > kMaxShapeBuilderBoundarySegments)
    return {{}, "Shape Builder supports at most 2048 flattened boundary segments"};
  double minimum = std::numeric_limits<double>::infinity();
  double maximum = -std::numeric_limits<double>::infinity();
  for (const auto& segment : segments) for (const double value :
       {segment.start.x, segment.start.y, segment.end.x, segment.end.y}) {
    minimum = std::min(minimum, value); maximum = std::max(maximum, value);
  }
  const double coordinate_tolerance = std::max(1.0, maximum - minimum) * 1.0e-8;
  constexpr double parameter_tolerance = 1.0e-9;
  std::size_t intersections{};
  const auto candidates = intersection_candidates(segments, parameter_tolerance);
  for (std::size_t first = 0; first < segments.size(); ++first) {
    for (const std::size_t second : candidates[first]) {
      intersections += add_intersections(segments[first], segments[second],
                                         parameter_tolerance);
      if (intersections > kMaxShapeBuilderIntersections)
        return {{}, "Shape Builder supports at most 16384 boundary intersections"};
    }
  }

  std::vector<Vertex> vertices;
  std::unordered_map<std::pair<long long, long long>, std::size_t, IndexPairHash> vertex_by_key;
  const auto vertex = [&](Point point) {
    const std::pair<long long, long long> key{std::llround(point.x / coordinate_tolerance),
                                              std::llround(point.y / coordinate_tolerance)};
    if (const auto found = vertex_by_key.find(key); found != vertex_by_key.end())
      return found->second;
    const auto index = vertices.size();
    vertices.push_back({point, {}}); vertex_by_key.emplace(key, index); return index;
  };
  std::vector<Edge> edges;
  std::unordered_map<std::pair<std::size_t, std::size_t>, std::size_t, IndexPairHash> edge_by_key;
  for (auto& segment : segments) {
    std::ranges::sort(segment.splits);
    for (std::size_t index = 1; index < segment.splits.size(); ++index) {
      const auto first = vertex(point_at(segment, segment.splits[index - 1]));
      const auto second = vertex(point_at(segment, segment.splits[index]));
      if (first == second) continue;
      const std::pair<std::size_t, std::size_t> key{std::min(first, second),
                                                    std::max(first, second)};
      if (edge_by_key.contains(key)) continue;
      const auto edge = edges.size();
      edges.push_back({first, second}); edge_by_key.emplace(key, edge);
      vertices[first].outgoing.push_back(edge * 2);
      vertices[second].outgoing.push_back(edge * 2 + 1);
    }
  }
  if (edges.empty()) return {{}, "The selected curves do not enclose a Shape Builder region"};
  const auto start_of = [&](std::size_t half) {
    return (half & 1U) == 0U ? edges[half / 2].first : edges[half / 2].second;
  };
  const auto end_of = [&](std::size_t half) {
    return (half & 1U) == 0U ? edges[half / 2].second : edges[half / 2].first;
  };
  for (auto& value : vertices) std::ranges::sort(value.outgoing, {}, [&](std::size_t half) {
    const Point end = vertices[end_of(half)].point;
    return std::atan2(end.y - value.point.y, end.x - value.point.x);
  });

  // Disconnected boundary components (one shape nested inside another) share no
  // vertices, so their walks are linked below by containment instead.
  std::vector<std::size_t> component(vertices.size());
  for (std::size_t index = 0; index < component.size(); ++index) component[index] = index;
  const auto component_of = [&](std::size_t index) {
    while (component[index] != index) index = component[index] = component[component[index]];
    return index;
  };
  for (const auto& edge : edges) component[component_of(edge.first)] = component_of(edge.second);

  std::vector<FaceWalk> faces;
  std::vector<FaceWalk> outer_walks;
  std::unordered_set<std::size_t> visited;
  const double area_tolerance = coordinate_tolerance * coordinate_tolerance * 4.0;
  for (std::size_t initial = 0; initial < edges.size() * 2; ++initial) {
    if (visited.contains(initial)) continue;
    std::vector<Point> points;
    std::size_t current = initial;
    bool closed{};
    for (std::size_t work = 0; work <= edges.size() * 2; ++work) {
      if (visited.contains(current)) { closed = current == initial; break; }
      visited.insert(current); points.push_back(vertices[start_of(current)].point);
      auto& destination = vertices[end_of(current)];
      const std::size_t twin = current ^ 1U;
      const auto found = std::ranges::find(destination.outgoing, twin);
      if (found == destination.outgoing.end()) break;
      const auto twin_index = static_cast<std::size_t>(found - destination.outgoing.begin());
      current = destination.outgoing[(twin_index + destination.outgoing.size() - 1) %
                                     destination.outgoing.size()];
      if (current == initial) { closed = true; break; }
    }
    if (!closed || points.size() < 3) continue;
    const double area = signed_area(points);
    FaceWalk walk{std::move(points), component_of(start_of(initial)), area};
    if (area > area_tolerance) faces.push_back(std::move(walk));
    else if (area < -area_tolerance) outer_walks.push_back(std::move(walk));
    if (faces.size() > kMaxShapeBuilderFaces)
      return {{}, "Shape Builder supports at most 512 enclosed faces"};
  }
  // Each nested component cuts a hole in the smallest face of another component
  // that contains it, so every point belongs to exactly one planar region.
  std::vector<std::shared_ptr<const CanonicalPath>> outlines;
  outlines.reserve(faces.size());
  for (const auto& face : faces) outlines.push_back(face_path(face.points));
  std::vector<std::vector<const FaceWalk*>> face_holes(faces.size());
  for (const auto& hole : outer_walks) {
    std::optional<std::size_t> owner;
    for (std::size_t index = 0; index < faces.size(); ++index) {
      if (faces[index].component == hole.component ||
          !point_in_path(*outlines[index], hole.points.front())) continue;
      if (!owner || faces[index].area < faces[*owner].area) owner = index;
    }
    if (owner) face_holes[*owner].push_back(&hole);
  }
  for (std::size_t index = 0; index < faces.size(); ++index) {
    plan.regions.push_back({plan.regions.size(), face_holes[index].empty()
        ? outlines[index] : face_path(faces[index].points, face_holes[index])});
  }
  if (plan.regions.empty())
    return {{}, "The selected curves do not enclose a Shape Builder region"};
  return {std::move(plan), {}};
}

bool all_closed(const CanonicalPath& path) noexcept {
  bool active{}, closed{};
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::move) {
      if (active && !closed) return false;
      active = true; closed = false;
    } else if (element.verb == PathVerb::close) closed = true;
  }
  return active && closed;
}

std::vector<Candidate> source_candidates(const Document& document,
                                         const EvaluatedScene& scene) {
  std::vector<Candidate> result;
  std::unordered_set<std::string> used;
  for (const auto& item : scene.items) {
    const Uuid id = item.source.text().empty() ? item.owner : item.source;
    if (used.contains(id.text()) || !document.contains_node(id) ||
        !document.effective_visibility(id) ||
        document.effective_lock(id, LockScope::selection) ||
        document.effective_lock(id, LockScope::hierarchy) ||
        document.enabled_of(id) == std::optional<bool>{false}) continue;
    const bool supported = document.find_primitive(id) ||
                           document.find_path(id);
    if (!supported || !item.path) continue;
    const auto world_path = transform_canonical_path(item.path, item.world_matrix);
    if (!world_path || world_path->elements.empty()) continue;
    const auto* appearance = document.appearance.appearance_of(id);
    const AppearanceEntry* fill{};
    const AppearanceEntry* stroke{};
    std::size_t enabled_strokes{};
    if (appearance) for (const auto& entry : appearance->base_entries) {
      if (!entry.enabled) continue;
      if (entry.kind == AppearanceEntryKind::fill && !fill) fill = &entry;
      if (entry.kind == AppearanceEntryKind::stroke) { stroke = &entry; ++enabled_strokes; }
    }
    ShapeBuilderSourceKind kind;
    Color color;
    double stroke_width = 3.0;
    if (fill && all_closed(*world_path)) {
      kind = ShapeBuilderSourceKind::fill; color = fill->color;
    } else if (stroke && enabled_strokes == 1) {
      kind = ShapeBuilderSourceKind::boundary; color = stroke->color;
      stroke_width = stroke->stroke_width;
    } else continue;
    const auto* board = document.owning_artboard(id);
    if (!board) continue;
    std::vector<AppearanceEntry> result_appearance;
    if (kind == ShapeBuilderSourceKind::fill) {
      result_appearance = appearance->base_entries;
    } else {
      auto boundary_fill = *stroke;
      boundary_fill.kind = AppearanceEntryKind::fill;
      result_appearance.push_back(std::move(boundary_fill));
    }
    ShapeBuilderSource source{id, kind, world_path, item.world_matrix,
        world_path->fill_rule, kind == ShapeBuilderSourceKind::boundary
            ? item.transformed_bounds : world_path->bounds,
        board->id, document.parent_of(id), color, stroke_width,
        std::move(result_appearance), kind == ShapeBuilderSourceKind::fill &&
                                      (item.modifiers.empty() || (!item.modifier_mappings.empty() &&
                                          std::ranges::all_of(item.modifier_mappings,
                                            [](const auto& mapping) { return mapping.projective.has_value(); })))};
    result.push_back({std::move(source), &item}); used.insert(id.text());
  }
  return result;
}

bool same_parent(const ShapeBuilderSource& left, const ShapeBuilderSource& right) noexcept {
  return left.parent == right.parent && left.artboard == right.artboard;
}
bool bounds_overlap(Rect left, Rect right) noexcept {
  return left.x <= right.x + right.width && right.x <= left.x + left.width &&
      left.y <= right.y + right.height && right.y <= left.y + left.height;
}
bool bounds_contains(Rect bounds, Point point) noexcept {
  return point.x >= bounds.x && point.x <= bounds.x + bounds.width &&
      point.y >= bounds.y && point.y <= bounds.y + bounds.height;
}
bool candidate_hit(const Candidate& candidate, Point point) noexcept {
  if (candidate.source.kind == ShapeBuilderSourceKind::fill)
    return point_in_path(*candidate.source.world_path, point);
  return point_on_stroke(*candidate.source.world_path, point,
                         candidate.source.stroke_width, StrokeCap::round, 3.0);
}

std::vector<Uuid> top_level_selection(const Document& document,
                                      const std::vector<Uuid>& selection) {
  std::vector<Uuid> result;
  for (const auto& id : selection) {
    if (!document.contains_node(id) || std::ranges::find(result, id) != result.end()) continue;
    bool selected_ancestor{};
    auto parent = document.parent_of(id);
    while (parent) {
      if (std::ranges::find(selection, *parent) != selection.end()) {
        selected_ancestor = true; break;
      }
      parent = document.parent_of(*parent);
    }
    if (!selected_ancestor) result.push_back(id);
  }
  return result;
}

ShapeBuilderPlanResult prepare_from_candidates(
    const Document& document, const std::vector<Candidate>& candidates,
    const std::vector<Uuid>& selection) {
  const auto ids = top_level_selection(document, selection);
  if (ids.size() < kMinShapeBuilderOperands || ids.size() > kMaxShapeBuilderOperands)
    return {{}, "Select 1–8 filled shapes or stroked sibling curves"};
  const auto candidate_id = [](const Candidate& value) -> const Uuid& {
    return value.source.id;
  };
  const auto first = std::ranges::find(candidates, ids.front(), candidate_id);
  if (first == candidates.end())
    return {{}, "Shape Builder supports vector paths, retained shapes, and evaluated modifier results"};
  if (std::ranges::any_of(ids, [&](const Uuid& id) {
        const auto found = std::ranges::find(candidates, id, candidate_id);
        return found == candidates.end() || !same_parent(first->source, found->source);
      })) return {{}, "Shape Builder requires sibling shapes in one hierarchy"};
  if (first->source.parent && !document.find_group(*first->source.parent))
    return {{}, "Shape Builder does not edit Boolean, Compound, or generated hierarchies"};

  ShapeBuilderPlan plan;
  plan.document_revision = document.mutation_revision();
  plan.selection = ids;
  plan.primary = ids.back();
  plan.parent = first->source.parent;
  plan.artboard = first->source.artboard;
  const auto* siblings = plan.parent ? document.children_of(*plan.parent)
      : &document.find_artboard(plan.artboard)->children;
  for (const auto& sibling : *siblings) if (std::ranges::find(ids, sibling) != ids.end())
    plan.source_ids.push_back(sibling);
  if (plan.source_ids.size() != ids.size())
    return {{}, "Shape Builder requires sibling shapes in one hierarchy"};
  for (const auto& id : plan.source_ids) {
    const auto found = std::ranges::find(candidates, id, candidate_id);
    plan.sources.push_back(found->source);
  }
  return arrangement(std::move(plan));
}

}  // namespace

ShapeBuilderPlanResult prepare_shape_builder(const Document& document,
                                             const EvaluatedScene& scene,
                                             const std::vector<Uuid>& selection) {
  return prepare_from_candidates(document, source_candidates(document, scene), selection);
}

ShapeBuilderPlanResult discover_shape_builder(const Document& document,
                                              const EvaluatedScene& scene,
                                              Point world) {
  const auto candidates = source_candidates(document, scene);
  const auto seed = std::find_if(candidates.rbegin(), candidates.rend(),
                                 [&](const Candidate& value) {
                                   return candidate_hit(value, world);
                                 });
  if (seed == candidates.rend()) {
    std::unordered_set<std::string> visited;
    for (auto candidate = candidates.rbegin(); candidate != candidates.rend(); ++candidate) {
      if (visited.contains(candidate->source.id.text())) continue;
      std::vector<const Candidate*> component{&*candidate};
      visited.insert(candidate->source.id.text());
      for (std::size_t index = 0;
           index < component.size() && component.size() <= kMaxShapeBuilderOperands;
           ++index) {
        for (const auto& sibling : candidates) {
          if (visited.contains(sibling.source.id.text()) ||
              !same_parent(candidate->source, sibling.source) ||
              !bounds_overlap(component[index]->source.bounds, sibling.source.bounds)) continue;
          visited.insert(sibling.source.id.text()); component.push_back(&sibling);
        }
      }
      if (component.size() > kMaxShapeBuilderOperands) continue;
      Rect bounds = component.front()->source.bounds;
      for (const auto* value : component) bounds = united(bounds, value->source.bounds);
      if (!bounds_contains(bounds, world)) continue;
      std::vector<Uuid> ids;
      for (const auto* value : component) if (value != &*candidate) ids.push_back(value->source.id);
      ids.push_back(candidate->source.id);
      auto prepared = prepare_from_candidates(document, candidates, ids);
      if (prepared.plan && shape_builder_region_at_point(*prepared.plan, world)) return prepared;
    }
    return {{}, "Paint inside a region enclosed by visible curves"};
  }
  std::vector<const Candidate*> siblings;
  for (const auto& candidate : candidates)
    if (same_parent(seed->source, candidate.source)) siblings.push_back(&candidate);
  std::vector<const Candidate*> direct;
  for (const auto* candidate : siblings) if (candidate_hit(*candidate, world)) direct.push_back(candidate);
  std::unordered_set<std::string> included;
  const auto first_direct = direct.size() > kMaxShapeBuilderOperands
      ? direct.end() - static_cast<std::ptrdiff_t>(kMaxShapeBuilderOperands) : direct.begin();
  for (auto value = first_direct; value != direct.end(); ++value)
    included.insert((*value)->source.id.text());
  included.insert(seed->source.id.text());
  bool expanded = true;
  while (expanded && included.size() < kMaxShapeBuilderOperands) {
    expanded = false;
    for (const auto* candidate : siblings) {
      if (included.contains(candidate->source.id.text())) continue;
      const bool overlaps = std::ranges::any_of(siblings, [&](const Candidate* current) {
        return included.contains(current->source.id.text()) &&
               bounds_overlap(current->source.bounds, candidate->source.bounds);
      });
      if (!overlaps) continue;
      included.insert(candidate->source.id.text()); expanded = true;
      if (included.size() >= kMaxShapeBuilderOperands) break;
    }
  }
  std::vector<Uuid> ids;
  for (const auto* candidate : siblings)
    if (included.contains(candidate->source.id.text()) && candidate->source.id != seed->source.id)
      ids.push_back(candidate->source.id);
  ids.push_back(seed->source.id);
  return prepare_from_candidates(document, candidates, ids);
}

std::optional<Uuid> shape_builder_source_at_point(
    const Document& document, const EvaluatedScene& scene,
    const std::vector<Uuid>& existing, Point world) {
  const auto candidates = source_candidates(document, scene);
  const Candidate* first{};
  if (!existing.empty()) {
    const auto found = std::ranges::find(candidates, existing.front(),
        [](const Candidate& value) -> const Uuid& { return value.source.id; });
    if (found != candidates.end()) first = &*found;
  }
  for (auto candidate = candidates.rbegin(); candidate != candidates.rend(); ++candidate) {
    if (std::ranges::find(existing, candidate->source.id) != existing.end() ||
        (first && !same_parent(first->source, candidate->source)) ||
        !candidate_hit(*candidate, world)) continue;
    return candidate->source.id;
  }
  return std::nullopt;
}

const ShapeBuilderRegion* shape_builder_region_at_point(
    const ShapeBuilderPlan& plan, Point world) noexcept {
  const auto found = std::ranges::find_if(plan.regions, [&](const auto& region) {
    return region.geometry && point_in_path(*region.geometry, world);
  });
  return found == plan.regions.end() ? nullptr : &*found;
}

std::shared_ptr<const CanonicalPath> combine_shape_builder_regions(
    const std::vector<ShapeBuilderRegion>& regions) {
  auto result = std::make_shared<CanonicalPath>();
  for (const auto& region : regions) {
    if (!region.geometry) continue;
    result->elements.insert(result->elements.end(), region.geometry->elements.begin(),
                            region.geometry->elements.end());
    result->bounds = result->bounds.empty() ? region.geometry->bounds
                                            : united(result->bounds, region.geometry->bounds);
  }
  return result;
}

ShapeBuilderPlanResult arrange_path_boundaries(
    const std::vector<std::shared_ptr<const CanonicalPath>>& paths, double tolerance) {
  ShapeBuilderPlan plan;
  for (const auto& path : paths) if (path && !path->elements.empty()) {
    ShapeBuilderSource source;
    source.world_path = path;
    plan.sources.push_back(std::move(source));
  }
  return arrangement(std::move(plan), tolerance);
}

}  // namespace vecto::core
