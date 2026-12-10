#include "generate_topology.hpp"
#include "field_spaced_resample.hpp"
#include "curve_sites.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "constrained_delaunay.hpp"
#include "point_math.hpp"
#include "../evaluation/scalar_noise_evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <queue>
#include <set>
#include <tuple>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::GenerateModifierIntent;
using core::PathElement;
using core::PathVerb;
using core::Point;

constexpr double kEpsilon = 1.0e-8;
constexpr std::size_t kMaxPoints = 2048;
constexpr std::size_t kMaxTriangles = 8192;

using point_math::add;
using point_math::cubic_point;
using point_math::lerp;
using point_math::mul;
using point_math::orientation;
using point_math::sub;
using point_math::update_bounds;
double distance_squared(Point a, Point b) {
  const Point delta = sub(b, a); return delta.x * delta.x + delta.y * delta.y;
}
double distance(Point a, Point b) { return std::sqrt(distance_squared(a, b)); }
Point unit(Point value) {
  const double magnitude = std::hypot(value.x, value.y);
  return magnitude > kEpsilon ? mul(value, 1.0 / magnitude) : Point{};
}
bool same(Point a, Point b) { return distance_squared(a, b) <= kEpsilon * kEpsilon; }

// `source`/`element`: the input element a segment comes from, whose sets it carries.
struct Segment final { Point c1{}, c2{}, end{}; bool line{}; std::size_t element{}; bool connection{};
  const CanonicalPath* source{}; };
// A source anchor, which Selection Set Fields read: the element ending at it.
struct EndSite final { const CanonicalPath* path{}; std::size_t element{}; };
struct Curve final { Point start{}; std::vector<Segment> segments; bool closed{};
  const CanonicalPath* source{}; core::Uuid selection_owner{};
  std::vector<const CanonicalPath*> sources;
  EndSite start_site, end_site; };  // the source anchors at the open ends

Segment line_segment(Point start, Point end) { return {start, end, end, true}; }

std::vector<Curve> curves_from_path(const CanonicalPath& path) {
  std::vector<Curve> curves;
  Curve current;
  Point cursor{};
  bool active = false;
  const auto finish = [&] {
    if (active && !current.segments.empty()) curves.push_back(std::move(current));
    current = {}; active = false;
  };
  for (std::size_t index = 0; index < path.elements.size(); ++index) {
    const auto& element = path.elements[index];
    switch (element.verb) {
      case PathVerb::move:
        finish(); current.source = &path; current.start = element.points[0]; cursor = current.start; active = true;
        current.start_site = current.end_site = {&path, index};
        break;
      case PathVerb::line:
        if (active) { current.segments.push_back(line_segment(cursor, element.points[0])); cursor = element.points[0]; }
        break;
      case PathVerb::quadratic:
        if (active) {
          const Point control = element.points[0], end = element.points[1];
          current.segments.push_back({lerp(cursor, control, 2.0 / 3.0),
                                      lerp(end, control, 2.0 / 3.0), end, false});
          cursor = end;
        }
        break;
      case PathVerb::cubic:
        if (active) {
          current.segments.push_back({element.points[0], element.points[1],
                                      element.points[2], false});
          cursor = element.points[2];
        }
        break;
      case PathVerb::close:
        if (active) {
          if (!same(cursor, current.start)) {
            current.segments.push_back(line_segment(cursor, current.start));
            current.segments.back().element = index;
          }
          current.closed = true; finish();
        }
        break;
    }
    if (active && !current.segments.empty()) {
      current.segments.back().element = index;
      current.segments.back().source = &path;
      current.end_site = {&path, index};
    }
  }
  finish();
  return curves;
}

std::vector<Curve> all_curves(const std::vector<CanonicalPath>& input) {
  std::vector<Curve> output;
  for (const auto& path : input) {
    auto parsed = curves_from_path(path);
    output.insert(output.end(), std::make_move_iterator(parsed.begin()),
                  std::make_move_iterator(parsed.end()));
  }
  return output;
}

// Elements carry the sets of the input elements they come from, so later modifiers
// can still read upstream sets.
void append_curve(CanonicalPath& path, const Curve& curve) {
  if (curve.segments.empty()) return;
  path.elements.push_back({PathVerb::move, {{curve.start, {}, {}}}});
  if (curve.start_site.path) core::inherit_selection(*curve.start_site.path, curve.start_site.element, path, path.elements.size() - 1);
  for (std::size_t index = 0; index < curve.segments.size(); ++index) {
    const auto& segment = curve.segments[index];
    if (segment.line) path.elements.push_back({PathVerb::line, {{segment.end, {}, {}}}});
    else path.elements.push_back({PathVerb::cubic, {{segment.c1, segment.c2, segment.end}}});
    if (segment.source) {
      const auto* next = index + 1 < curve.segments.size() ? &curve.segments[index + 1] : nullptr;
      const bool anchor = !next || next->source != segment.source || next->element != segment.element;
      core::inherit_selection(*segment.source, segment.element, path, path.elements.size() - 1, anchor);
    }
    if (!curve.selection_owner.text().empty()) {
      const char* key = segment.connection ? "generated/connections" : "generated/original";
      const auto first = path.elements.size() - 1;
      // Membership is a union of ranges; keep one label per contiguous run.
      if (!path.selections.empty() && path.selections.back().end == first &&
          path.selections.back().selection.owner == curve.selection_owner &&
          path.selections.back().selection.key == key)
        path.selections.back().end = path.elements.size();
      else path.selections.push_back({{curve.selection_owner, key}, first, path.elements.size()});
    }
  }
  if (curve.closed) path.elements.push_back({PathVerb::close, {}});
}

CanonicalPath path_from_curves(const std::vector<Curve>& curves) {
  CanonicalPath path;
  for (const auto& curve : curves) append_curve(path, curve);
  update_bounds(path);
  return path;
}

Curve linear_curve(std::vector<Point> points, bool closed) {
  Curve curve;
  if (closed && points.size() > 1 && same(points.front(), points.back())) points.pop_back();
  if (points.size() < (closed ? 3U : 2U)) return curve;
  curve.start = points.front(); curve.closed = closed;
  for (std::size_t index = 1; index < points.size(); ++index)
    curve.segments.push_back(line_segment(points[index - 1], points[index]));
  if (closed) curve.segments.push_back(line_segment(points.back(), points.front()));
  return curve;
}

void flatten_cubic(Point p0, Point p1, Point p2, Point p3, double tolerance,
                   int depth, std::vector<Point>& points) {
  const auto line_distance = [](Point p, Point a, Point b) {
    const Point edge = sub(b, a);
    const Point offset = sub(p, a);
    const double squared = edge.x * edge.x + edge.y * edge.y;
    const double t = squared > 0.0
        ? std::clamp((offset.x * edge.x + offset.y * edge.y) / squared, 0.0, 1.0)
        : 0.0;
    return std::hypot(offset.x - t * edge.x, offset.y - t * edge.y);
  };
  const auto is_flat = [&](const std::array<Point, 4>& p) {
    return line_distance(p[1], p[0], p[3]) <= tolerance && line_distance(p[2], p[0], p[3]) <= tolerance;
  };
  const auto emit_piece = [&](const std::array<Point, 4>& p) { points.push_back(p[3]); return true; };
  point_math::subdivide_cubic(std::array{p0, p1, p2, p3}, depth, 14, true, is_flat, emit_piece,
                              [](Point a, Point b) { return lerp(a, b, .5); });
}

// `sites`, when set, receives each point's CurveSite on the curve's source.
std::vector<Point> flatten_curve(const Curve& curve, double tolerance = .25, std::vector<CurveSite>* sites = nullptr) {
  std::vector<Point> points{curve.start};
  std::vector<bool> anchors{true};
  std::vector<std::size_t> elements{curve.start_site.element};
  Point start = curve.start;
  for (const auto& segment : curve.segments) {
    if (segment.line) points.push_back(segment.end);
    else flatten_cubic(start, segment.c1, segment.c2, segment.end, tolerance, 0, points);
    if (sites) {
      anchors.resize(points.size(), false);
      anchors.back() = true;
      elements.resize(points.size(), segment.element);
    }
    start = segment.end;
  }
  if (curve.closed && points.size() > 1 && same(points.front(), points.back())) {
    points.pop_back();
    if (sites) { anchors.pop_back(); elements.pop_back(); }
  }
  if (sites) *sites = polyline_sites(points, anchors, elements, curve.closed);
  return points;
}

#include "generate_topology_subdivide.inc"

struct Matrix final { double a{1}, b{}, c{}, d{1}, tx{}, ty{}; };
Point mapped(Matrix m, Point p) { return {m.a * p.x + m.c * p.y + m.tx,
                                          m.b * p.x + m.d * p.y + m.ty}; }
Matrix rotation(Point center, double degrees) {
  const double radians = degrees * std::numbers::pi / 180.0;
  const double cosine = std::cos(radians), sine = std::sin(radians);
  return {cosine, sine, -sine, cosine,
          center.x - cosine * center.x + sine * center.y,
          center.y - sine * center.x - cosine * center.y};
}
Matrix reflection(Point center, double degrees) {
  const double radians = degrees * std::numbers::pi / 180.0;
  const double cosine = std::cos(2 * radians), sine = std::sin(2 * radians);
  return {cosine, sine, sine, -cosine,
          center.x - cosine * center.x - sine * center.y,
          center.y - sine * center.x + cosine * center.y};
}
Matrix compose(Matrix left, Matrix right) {
  return {left.a * right.a + left.c * right.b, left.b * right.a + left.d * right.b,
          left.a * right.c + left.c * right.d, left.b * right.c + left.d * right.d,
          left.a * right.tx + left.c * right.ty + left.tx,
          left.b * right.tx + left.d * right.ty + left.ty};
}
CanonicalPath transformed(CanonicalPath path, Matrix matrix) {
  for (auto& element : path.elements) {
    const int count = element.verb == PathVerb::cubic ? 3 :
        element.verb == PathVerb::quadratic ? 2 :
        (element.verb == PathVerb::move || element.verb == PathVerb::line ? 1 : 0);
    for (int index = 0; index < count; ++index) element.points[index] = mapped(matrix, element.points[index]);
  }
  update_bounds(path); return path;
}

bool half_plane(Point point, Point center, Point ray, bool keep_left) {
  const double cross = ray.x * (point.y - center.y) - ray.y * (point.x - center.x);
  return keep_left ? cross >= -kEpsilon : cross <= kEpsilon;
}
Point half_intersection(Point a, Point b, Point center, Point ray) {
  const Point edge = sub(b, a), relative = sub(a, center);
  const double numerator = -(ray.x * relative.y - ray.y * relative.x);
  const double denominator = ray.x * edge.y - ray.y * edge.x;
  return std::abs(denominator) <= kEpsilon ? a : lerp(a, b, numerator / denominator);
}
std::vector<Point> clip_polygon(std::vector<Point> points, Point center, Point ray, bool keep_left) {
  std::vector<Point> output;
  if (points.empty()) return output;
  Point previous = points.back(); bool previous_inside = half_plane(previous, center, ray, keep_left);
  for (Point point : points) {
    const bool inside = half_plane(point, center, ray, keep_left);
    if (inside != previous_inside) output.push_back(half_intersection(previous, point, center, ray));
    if (inside) output.push_back(point);
    previous = point; previous_inside = inside;
  }
  return output;
}
std::vector<std::vector<Point>> clip_open(std::vector<Point> points, Point center,
                                         Point ray, bool keep_left) {
  std::vector<std::vector<Point>> fragments; std::vector<Point> current;
  for (std::size_t index = 1; index < points.size(); ++index) {
    const Point a = points[index - 1], b = points[index];
    const bool a_in = half_plane(a, center, ray, keep_left);
    const bool b_in = half_plane(b, center, ray, keep_left);
    if (a_in && current.empty()) current.push_back(a);
    if (a_in && b_in) current.push_back(b);
    else if (a_in) { current.push_back(half_intersection(a, b, center, ray));
      if (current.size() > 1) fragments.push_back(current);
      current.clear(); }
    else if (b_in) current = {half_intersection(a, b, center, ray), b};
  }
  if (current.size() > 1) fragments.push_back(std::move(current));
  return fragments;
}

CanonicalPath symmetry_base(const std::vector<Curve>& curves, const GenerateModifierIntent& intent) {
  if (!intent.symmetry_trim_overlap) return path_from_curves(curves);
  const double sector = 180.0 / intent.symmetry_axes;
  const double lower_angle = intent.symmetry_angle * std::numbers::pi / 180.0;
  const double upper_angle = (intent.symmetry_angle + sector) * std::numbers::pi / 180.0;
  const Point lower{std::cos(lower_angle), std::sin(lower_angle)};
  const Point upper{std::cos(upper_angle), std::sin(upper_angle)};
  std::vector<Curve> clipped;
  for (const auto& curve : curves) {
    auto points = flatten_curve(curve);
    if (curve.closed) {
      points = clip_polygon(clip_polygon(std::move(points), intent.symmetry_center, lower, true),
                            intent.symmetry_center, upper, false);
      auto output = linear_curve(std::move(points), true);
      if (!output.segments.empty()) clipped.push_back(std::move(output));
    } else {
      for (auto lower_fragment : clip_open(std::move(points), intent.symmetry_center, lower, true)) {
        for (auto upper_fragment : clip_open(std::move(lower_fragment), intent.symmetry_center, upper, false)) {
          auto output = linear_curve(std::move(upper_fragment), false);
          if (!output.segments.empty()) clipped.push_back(std::move(output));
        }
      }
    }
  }
  return path_from_curves(clipped);
}

// A Field read at a point between two source anchors (Weld, Bridge, Close Gaps pairs).
using PairField = std::function<double(Point, EndSite, EndSite)>;

// True when the Input's point set leaves out the anchor ending `element` of `path`.
// The closing segment ends at the contour's first anchor, its move element.
bool anchor_held(const GenerateEvaluationContext& context, const CanonicalPath* path, std::size_t element) {
  if (!context.input_held || !path) return false;
  if (element < path->elements.size() && path->elements[element].verb == PathVerb::close) {
    while (element > 0 && path->elements[element].verb != PathVerb::move) --element;
  }
  return context.input_held(*path, element);
}

// `threshold_at`, when set, reads each candidate pair's distance at its midpoint
// below the `threshold` envelope (Field-driven Weld). `held`, when set, names the
// anchors a point set leaves out: they neither move nor take part in any weld.
std::vector<Curve> welded(std::vector<Curve> curves, double threshold, const PairField& threshold_at = {},
                          const std::function<bool(EndSite)>& held = {}) {
  struct Ref { std::size_t curve{}, endpoint{}; Point point{}; EndSite site; };
  std::vector<Ref> refs;
  std::vector<std::vector<std::size_t>> indices(curves.size());
  for (std::size_t curve_index = 0; curve_index < curves.size(); ++curve_index) {
    auto& curve = curves[curve_index];
    indices[curve_index].push_back(refs.size()); refs.push_back({curve_index, 0, curve.start, curve.start_site});
    for (std::size_t segment = 0; segment < curve.segments.size(); ++segment) {
      if (curve.closed && segment + 1 == curve.segments.size() && same(curve.segments[segment].end, curve.start))
        indices[curve_index].push_back(indices[curve_index].front());
      else { indices[curve_index].push_back(refs.size());
        refs.push_back({curve_index, segment + 1, curve.segments[segment].end,
                        {curve.source, curve.segments[segment].element}}); }
    }
  }
  if (refs.size() > 2048) return {};
  // Held anchors stay in clusters of their own, so they keep their position.
  std::vector<bool> fixed(refs.size());
  if (held) {
    for (std::size_t index = 0; index < refs.size(); ++index) fixed[index] = held(refs[index].site);
  }
  std::vector<std::size_t> parent(refs.size()); std::iota(parent.begin(), parent.end(), 0);
  const auto root = [&](auto&& self, std::size_t index) -> std::size_t {
    return parent[index] == index ? index : parent[index] = self(self, parent[index]);
  };
  for (std::size_t left = 0; left < refs.size(); ++left)
    for (std::size_t right = left + 1; right < refs.size(); ++right)
      if (!fixed[left] && !fixed[right] &&
          distance_squared(refs[left].point, refs[right].point) <= std::max(1., 4. * threshold * threshold)) // Loose bound retains rounded/underflow boundary cases.
        if (const double gap = distance(refs[left].point, refs[right].point); gap <= threshold &&
            (!threshold_at || gap <= threshold_at(lerp(refs[left].point, refs[right].point, .5),
                                                  refs[left].site, refs[right].site)))
          parent[root(root, right)] = root(root, left);
  std::vector<Point> sums(refs.size()); std::vector<std::size_t> counts(refs.size());
  for (std::size_t index = 0; index < refs.size(); ++index) {
    const auto key = root(root, index); sums[key] = add(sums[key], refs[index].point); ++counts[key];
  }
  std::vector<Point> targets(refs.size());
  for (std::size_t index = 0; index < refs.size(); ++index) {
    const auto key = root(root, index); targets[index] = mul(sums[key], 1.0 / counts[key]);
  }
  std::vector<Curve> output;
  for (std::size_t curve_index = 0; curve_index < curves.size(); ++curve_index) {
    const auto& source = curves[curve_index]; Curve curve;
    curve.start = targets[indices[curve_index][0]]; curve.closed = source.closed;
    curve.source = source.source;
    curve.start_site = source.start_site;
    curve.end_site = source.end_site;
    Point old_start = source.start, new_start = curve.start;
    for (std::size_t segment_index = 0; segment_index < source.segments.size(); ++segment_index) {
      const auto& source_segment = source.segments[segment_index];
      const Point new_end = targets[indices[curve_index][segment_index + 1]];
      if (!same(new_start, new_end)) {
        curve.segments.push_back({add(source_segment.c1, sub(new_start, old_start)),
                                  add(source_segment.c2, sub(new_end, source_segment.end)),
                                  new_end, source_segment.line, source_segment.element, source_segment.connection,
                                  source_segment.source});
      }
      old_start = source_segment.end; new_start = new_end;
    }
    if (!curve.segments.empty()) output.push_back(std::move(curve));
  }
  return output;
}

Curve reversed(Curve source) {
  std::vector<Point> starts{source.start};
  for (const auto& segment : source.segments) starts.push_back(segment.end);
  Curve output; output.start = starts.back(); output.closed = source.closed;
  output.source = source.source; output.selection_owner = source.selection_owner;
  output.sources = std::move(source.sources);
  output.start_site = source.end_site; output.end_site = source.start_site;
  for (std::size_t index = source.segments.size(); index-- > 0;) {
    const auto& segment = source.segments[index];
    output.segments.push_back({segment.c2, segment.c1, starts[index], segment.line,
                               segment.element, segment.connection, segment.source});
  }
  return output;
}
Point end_point(const Curve& curve) { return curve.segments.empty() ? curve.start : curve.segments.back().end; }
Point start_tangent(const Curve& curve) {
  if (curve.segments.empty()) return {1, 0};
  const auto& segment = curve.segments.front();
  Point tangent = unit(sub(segment.c1, curve.start));
  if (same(tangent, {})) tangent = unit(sub(segment.end, curve.start));
  return same(tangent, {}) ? Point{1, 0} : tangent;
}
Point end_tangent(const Curve& curve) {
  if (curve.segments.empty()) return {1, 0};
  const auto& segment = curve.segments.back();
  Point tangent = unit(sub(segment.end, segment.c2));
  if (same(tangent, {})) {
    const Point start = curve.segments.size() > 1 ? curve.segments[curve.segments.size() - 2].end : curve.start;
    tangent = unit(sub(segment.end, start));
  }
  return same(tangent, {}) ? Point{1, 0} : tangent;
}
std::vector<Segment> connector(const Curve& first, const Curve& second, double curvature, bool smooth) {
  const Point start = end_point(first), end = second.start; const double gap = distance(start, end);
  if (gap <= kEpsilon) return {};
  if (!smooth) return {line_segment(start, end)};
  const Point outgoing = end_tangent(first), incoming = start_tangent(second);
  if (std::abs(curvature) <= kEpsilon) {
    const double handle = gap / 3.0;
    return {{add(start, mul(outgoing, handle)), sub(end, mul(incoming, handle)), end, false}};
  }
  const Point normal = unit({-(end.y - start.y), end.x - start.x});
  const Point midpoint = add(lerp(start, end, .5), mul(normal, gap * curvature * .5));
  const Point middle_tangent = unit(sub(end, start)); const double handle = gap / 6.0;
  return {{add(start, mul(outgoing, handle)), sub(midpoint, mul(middle_tangent, handle)), midpoint, false},
          {add(midpoint, mul(middle_tangent, handle)), sub(end, mul(incoming, handle)), end, false}};
}

#include "generate_topology_bridge.inc"

struct Triangle final { std::size_t a{}, b{}, c{}; };
bool circumcircle_contains(Point a, Point b, Point c, Point p) {
  const double determinant = point_math::incircle(a, b, c, p);
  return orientation(a, b, c) > 0 ? determinant > kEpsilon : determinant < -kEpsilon;
}
std::vector<Triangle> delaunay(const std::vector<Point>& source) {
  if (source.size() < 3 || source.size() > kMaxPoints) return {};
  double min_x = source[0].x, max_x = min_x, min_y = source[0].y, max_y = min_y;
  for (Point p : source) { min_x = std::min(min_x, p.x); max_x = std::max(max_x, p.x);
    min_y = std::min(min_y, p.y); max_y = std::max(max_y, p.y); }
  const double extent = std::max(max_x - min_x, max_y - min_y);
  if (extent <= kEpsilon) return {};
  const Point center{(min_x + max_x) * .5, (min_y + max_y) * .5};
  std::vector<Point> points = source;
  points.push_back({center.x - extent * 32, center.y - extent * 2});
  points.push_back({center.x, center.y + extent * 32});
  points.push_back({center.x + extent * 32, center.y - extent * 2});
  const std::size_t super = source.size(); std::vector<Triangle> triangles{{super, super + 1, super + 2}};
  // Cavity boundary edges keyed by sorted endpoints; buffers are reused across
  // insertions and sorted by key to keep the former ordered-map emission order.
  using EdgeKey = std::pair<std::size_t, std::size_t>;
  std::vector<std::pair<EdgeKey, EdgeKey>> boundary;
  std::vector<bool> bad;
  std::vector<Triangle> retained;
  for (std::size_t point = 0; point < source.size(); ++point) {
    bad.assign(triangles.size(), false); boundary.clear();
    for (std::size_t index = 0; index < triangles.size(); ++index) {
      const auto triangle = triangles[index];
      if (!circumcircle_contains(points[triangle.a], points[triangle.b], points[triangle.c], points[point])) continue;
      bad[index] = true;
      for (auto edge : {std::pair{triangle.a, triangle.b}, std::pair{triangle.b, triangle.c}, std::pair{triangle.c, triangle.a}}) {
        const EdgeKey key = std::minmax(edge.first, edge.second);
        const auto found = std::ranges::find(boundary, key, &std::pair<EdgeKey, EdgeKey>::first);
        if (found != boundary.end()) { *found = boundary.back(); boundary.pop_back(); }
        else boundary.emplace_back(key, edge);
      }
    }
    std::ranges::sort(boundary, {}, &std::pair<EdgeKey, EdgeKey>::first);
    retained.clear();
    for (std::size_t index = 0; index < triangles.size(); ++index) if (!bad[index]) retained.push_back(triangles[index]);
    std::swap(triangles, retained);
    for (const auto& [key, edge] : boundary) {
      (void)key;
      triangles.push_back(orientation(points[edge.first], points[edge.second], points[point]) >= 0
          ? Triangle{edge.first, edge.second, point} : Triangle{edge.second, edge.first, point});
      if (triangles.size() > kMaxTriangles * 2) return {};
    }
  }
  std::erase_if(triangles, [&](Triangle triangle) {
    return triangle.a >= super || triangle.b >= super || triangle.c >= super;
  });
  return triangles;
}

bool point_in_contour(Point point, const std::vector<Point>& contour) {
  bool inside = false;
  for (std::size_t left = contour.size() - 1, right = 0; right < contour.size(); left = right++) {
    const Point a = contour[left], b = contour[right];
    if ((a.y > point.y) != (b.y > point.y) &&
        point.x < (b.x - a.x) * (point.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
  }
  return inside;
}
bool point_in_contours(Point point, const std::vector<std::vector<Point>>& contours) {
  bool inside = false; for (const auto& contour : contours) if (point_in_contour(point, contour)) inside = !inside;
  return inside;
}
void unique_points(std::vector<Point>& points) {
  std::vector<Point> output;
  for (Point point : points) if (std::ranges::none_of(output, [&](Point value) { return same(value, point); }))
    output.push_back(point);
  points = std::move(output);
}

std::vector<Curve> triangles_to_curves(const std::vector<Point>& points,
                                       const std::vector<Triangle>& triangles) {
  std::vector<Curve> curves; curves.reserve(triangles.size());
  for (Triangle triangle : triangles)
    curves.push_back(linear_curve({points[triangle.a], points[triangle.b], points[triangle.c]}, true));
  return curves;
}

std::uint32_t hash_value(std::int32_t x, std::int32_t y, std::uint32_t seed) {
  std::uint32_t value = static_cast<std::uint32_t>(x) * 0x9e3779b9U ^
      static_cast<std::uint32_t>(y) * 0x85ebca6bU ^ seed * 0xc2b2ae35U;
  value ^= value >> 16U; value *= 0x7feb352dU; value ^= value >> 15U; value *= 0x846ca68bU;
  return value ^ (value >> 16U);
}
double random_signed(std::int32_t x, std::int32_t y, std::uint32_t seed) {
  return static_cast<double>(hash_value(x, y, seed)) /
      static_cast<double>((std::numeric_limits<std::uint32_t>::max)()) * 2.0 - 1.0;
}
double trail_noise(Point point, const GenerateModifierIntent& intent, core::AffineTransform map) {
  return core::sample_scalar_noise(intent.trail_noise, {1, 1}, core::transform_point(map, point)).value_or(0.0);
}
double profile_value(const GenerateModifierIntent& intent, double t) {
  return t <= .5 ? std::lerp(intent.trail_profile[0], intent.trail_profile[1], t * 2) :
                   std::lerp(intent.trail_profile[1], intent.trail_profile[2], (t - .5) * 2);
}

GenerateResult result_from_curves(std::vector<Curve> curves, std::size_t budget) {
  GenerateResult result; std::size_t count{};
  for (const auto& curve : curves) count += curve.segments.size();
  if (count > budget) { result.overflow = true; return result; }
  auto path = path_from_curves(curves);
  if (!path.elements.empty()) result.paths.push_back({std::move(path), GenerateRole::primary});
  return result;
}

// Topology-preserving kinds (Subdivide, Segmentize) keep their sources' fill rule
// when every source shares it; mixed rules cannot share one output path.
GenerateResult result_keeping_fill_rule(const std::vector<CanonicalPath>& input,
    std::vector<Curve> curves, std::size_t budget) {
  auto result = result_from_curves(std::move(curves), budget);
  if (input.empty()) return result;
  const auto rule = input.front().fill_rule;
  if (std::ranges::all_of(input, [&](const CanonicalPath& path) { return path.fill_rule == rule; }))
    for (auto& path : result.paths) path.path.fill_rule = rule;
  return result;
}

GenerateResult result_from_join_sources(const std::vector<CanonicalPath>& input,
    const std::vector<Curve>& curves, std::size_t budget) {
  std::size_t count{};
  for (const auto& curve : curves) count += curve.segments.size();
  if (count > budget) return {{}, true};
  GenerateResult result;
  std::map<std::vector<std::size_t>, std::size_t> groups;
  for (const auto& curve : curves) {
    std::vector<std::size_t> sources;
    for (const auto* source : curve.sources) sources.push_back(static_cast<std::size_t>(source - input.data()));
    const auto [group, inserted] = groups.emplace(sources, result.paths.size());
    if (inserted) {
      auto& path = result.paths.emplace_back(CanonicalPath{}, GenerateRole::primary, sources.front());
      path.source_indices = std::move(sources);
      path.path.fill_rule = input[*path.source_index].fill_rule;
    }
    append_curve(result.paths[group->second].path, curve);
  }
  for (auto& path : result.paths) update_bounds(path.path);
  return result;
}

// Whether each segment of `curve` lies between two members of the Input's point set.
// Empty when the Input names no point set or every anchor is a member.
std::vector<bool> selected_segments(const Curve& curve, const GenerateEvaluationContext& context) {
  if (!context.input_held || !curve.source) return {};
  std::vector<bool> selected(curve.segments.size());
  bool any_held = false;
  for (std::size_t index = 0; index < curve.segments.size(); ++index) {
    const std::size_t start = index == 0 ? curve.start_site.element : curve.segments[index - 1].element;
    selected[index] = !anchor_held(context, curve.source, start) &&
        !anchor_held(context, curve.source, curve.segments[index].element);
    any_held = any_held || !selected[index];
  }
  if (!any_held) return {};
  return selected;
}

// Point lists of an open run of segments, or nullopt past the output budget.
using RunResample = std::function<std::optional<std::vector<Point>>(const Curve&)>;

// Segmentize under a point set: each run of selected segments is resampled as one
// open curve that keeps its two end anchors; every other segment stays as it is.
std::optional<Curve> segmentized_runs(const Curve& curve, const std::vector<bool>& selected,
                                      const RunResample& resample) {
  const std::size_t count = curve.segments.size();
  const auto start_of = [&](std::size_t index) {
    return index == 0 ? curve.start : curve.segments[index - 1].end;
  };
  const auto start_element = [&](std::size_t index) {
    return index == 0 ? curve.start_site.element : curve.segments[index - 1].element;
  };
  // A closed contour starts at a kept segment, so no run wraps past its first anchor.
  std::size_t first = 0;
  if (curve.closed && selected.front() && selected.back())
    first = static_cast<std::size_t>(std::ranges::find(selected, false) - selected.begin());
  // Rebuilt elements take their sets by geometry (with_source_sets), as whole contours do.
  const auto kept = [](Segment segment) {
    segment.source = nullptr;
    return segment;
  };
  Curve output;
  output.start = start_of(first);
  output.closed = curve.closed;
  for (std::size_t step = 0; step < count;) {
    const std::size_t index = (first + step) % count;
    if (!selected[index]) {
      output.segments.push_back(kept(curve.segments[index]));
      ++step;
      continue;
    }
    Curve run;
    run.start = start_of(index);
    run.source = curve.source;
    run.start_site = {curve.source, start_element(index)};
    while (step < count && selected[(first + step) % count]) {
      run.segments.push_back(curve.segments[(first + step) % count]);
      ++step;
    }
    auto sampled = resample(run);
    if (!sampled) return std::nullopt;
    if (sampled->size() < 2) {
      // A run without length keeps its segments.
      for (const auto& segment : run.segments) output.segments.push_back(kept(segment));
      continue;
    }
    sampled->front() = run.start;
    sampled->back() = run.segments.back().end;
    for (std::size_t point = 1; point < sampled->size(); ++point)
      output.segments.push_back(line_segment((*sampled)[point - 1], (*sampled)[point]));
  }
  return output;
}

#include "generate_flow_trails.inc"

}  // namespace

GenerateResult evaluate_generate_topology(const std::vector<CanonicalPath>& input,
                                          const GenerateModifierIntent& intent,
                                          std::size_t max_output_segments,
                                          const GenerateEvaluationContext& context) {
  auto curves = all_curves(input);
  const bool spatial = context.parameter_influence || context.parameter_value;
  // Field-driven distance limits: the envelope prunes candidates before sampling.
  const auto envelope = [&](std::string_view property, double base) {
    return context.maximum_value ? std::max(base, context.maximum_value(property, base)) : base;
  };
  // A pair reads both anchors' membership; spatial Fields read the midpoint once.
  const auto pair_field = [&](std::string_view property, double base, double minimum) -> PairField {
    if (!spatial) return {};
    return [&context, property, base, minimum](Point point, EndSite a, EndSite b) {
      const auto at = [&](EndSite site) {
        return site.path ? context.value(property, base, point, 0, *site.path, site.element)
                         : context.value(property, base, point, 0);
      };
      return std::max(minimum, context.fields_read_components ? 0.5 * (at(a) + at(b)) : at(a));
    };
  };
  const auto distance_at = [&](std::string_view property, double base) { return pair_field(property, base, 1.0e-6); };
  switch (intent.kind) {
    case core::GenerateModifierKind::subdivide:
      if (curves.size() > max_output_segments / intent.subdivisions) return {{}, true};
      if (auto output = subdivided(std::move(curves), intent.subdivisions, context, max_output_segments))
        return result_keeping_fill_rule(input, std::move(*output), max_output_segments);
      return {{}, true};
    case core::GenerateModifierKind::segmentize: {
      std::vector<Curve> output;
      std::size_t used{};
      const auto resample = [&](const Curve& curve) -> std::optional<std::vector<Point>> {
        std::vector<CurveSite> sites;
        const auto flat = flatten_curve(curve, .25, spatial && curve.source ? &sites : nullptr);
        return spatial
            ? std::optional{field_spaced_resample(flat, curve.closed, intent.segment_length,
                  [&](std::size_t edge, Point point, std::uint32_t sample) {
                    return std::max(1.0e-6, sites.empty()
                        ? context.value(core::kSegmentizeLength, intent.segment_length, point, sample)
                        : context.value(core::kSegmentizeLength, intent.segment_length, point, sample, *curve.source,
                                        site_on_edge(flat, sites, edge, point)));
                  })}
            : uniform_spaced_resample(flat, curve.closed, intent.segment_length,
                                      max_output_segments - used, kEpsilon);
      };
      for (const auto& curve : curves) {
        // A point set segmentizes only the segments between two of its members.
        if (const auto selected = selected_segments(curve, context); !selected.empty()) {
          auto rebuilt = segmentized_runs(curve, selected, resample);
          if (!rebuilt || rebuilt->segments.size() > max_output_segments - used) return {{}, true};
          used += rebuilt->segments.size();
          if (!rebuilt->segments.empty()) output.push_back(std::move(*rebuilt));
          continue;
        }
        auto sampled = resample(curve);
        if (!sampled) return {{}, true};
        auto rebuilt = linear_curve(std::move(*sampled), curve.closed);
        if (rebuilt.segments.size() > max_output_segments - used) return {{}, true};
        used += rebuilt.segments.size();
        if (!rebuilt.segments.empty()) output.push_back(std::move(rebuilt));
      }
      return result_keeping_fill_rule(input, std::move(output), max_output_segments);
    }
    case core::GenerateModifierKind::symmetry: {
      const CanonicalPath base = symmetry_base(curves, intent);
      CanonicalPath output; const std::uint32_t copies = intent.symmetry_axes * 2;
      const double sector = 180.0 / intent.symmetry_axes;
      const Matrix reflected = reflection(intent.symmetry_center, intent.symmetry_angle);
      for (std::uint32_t copy = 0; copy < copies; ++copy) {
        const Matrix matrix = intent.symmetry_pattern == core::SymmetryPattern::repeat
            ? rotation(intent.symmetry_center, copy * sector)
            : copy % 2 == 0 ? rotation(intent.symmetry_center, copy * sector)
                            : compose(rotation(intent.symmetry_center, (copy - 1) * sector), reflected);
        auto path = transformed(base, matrix);
        const auto first = output.elements.size();
        output.elements.insert(output.elements.end(), path.elements.begin(), path.elements.end());
        output.selections.push_back({{intent.id, copy == 0 ? "generated/original" : "generated/copies"},
                                     first, output.elements.size()});
      }
      update_bounds(output);
      const std::size_t count = static_cast<std::size_t>(std::ranges::count_if(output.elements,
          [](const PathElement& element) { return element.verb != PathVerb::move && element.verb != PathVerb::close; }));
      if (count > max_output_segments) return {{}, true};
      return {{{std::move(output), GenerateRole::primary}}, false};
    }
    case core::GenerateModifierKind::weld: {
      std::size_t anchors{}; for (const auto& curve : curves) anchors += curve.segments.size() + 1;
      if (anchors > 2048) return {{}, true};
      // A point set welds only its members.
      std::function<bool(EndSite)> held;
      if (context.input_held) {
        held = [&context](EndSite site) { return anchor_held(context, site.path, site.element); };
      }
      auto output = spatial
          ? welded(std::move(curves), envelope(core::kWeldDistance, intent.weld_distance),
                   distance_at(core::kWeldDistance, intent.weld_distance), held)
          : welded(std::move(curves), intent.weld_distance, {}, held);
      if (!context.preserve_weld_sources) return result_from_curves(std::move(output), max_output_segments);
      std::size_t segments{};
      for (const auto& curve : output) segments += curve.segments.size();
      if (segments > max_output_segments) return {{}, true};
      std::vector<CanonicalPath> paths(input.size());
      for (const auto& curve : output)
        append_curve(paths[static_cast<std::size_t>(curve.source - input.data())], curve);
      GenerateResult result;
      for (std::size_t i = 0; i < paths.size(); ++i) if (!paths[i].elements.empty()) {
        paths[i].fill_rule = input[i].fill_rule;
        update_bounds(paths[i]);
        result.paths.push_back({std::move(paths[i]), GenerateRole::primary, i});
      }
      return result;
    }
    case core::GenerateModifierKind::bridge: {
      if (curves.size() > 512) return {{}, true};
      for (auto& curve : curves) curve.selection_owner = intent.id;
      BridgeFields fields;
      if (spatial) fields = {distance_at(core::kBridgeMaximumDistance, intent.bridge_max_distance),
          pair_field(core::kBridgeCurvature, intent.bridge_curvature, -1.0e9)};
      auto output = bridge_curves(std::move(curves),
          spatial ? envelope(core::kBridgeMaximumDistance, intent.bridge_max_distance) : intent.bridge_max_distance,
          intent.bridge_curvature, false, true, context.preserve_join_sources, fields);
      return context.preserve_join_sources ? result_from_join_sources(input, output, max_output_segments)
          : result_from_curves(std::move(output), max_output_segments);
    }
    case core::GenerateModifierKind::close_gaps: {
      if (curves.size() > 512) return {{}, true};
      for (auto& curve : curves) curve.selection_owner = intent.id;
      auto output = bridge_curves(std::move(curves),
          spatial ? envelope(core::kCloseGapsDistance, intent.close_gap_distance) : intent.close_gap_distance,
          0.0, true, intent.close_gap_smooth, context.preserve_join_sources,
          {distance_at(core::kCloseGapsDistance, intent.close_gap_distance), {}});
      return context.preserve_join_sources ? result_from_join_sources(input, output, max_output_segments)
          : result_from_curves(std::move(output), max_output_segments);
    }
    case core::GenerateModifierKind::triangulate:
    case core::GenerateModifierKind::delaunay: {
      std::vector<std::vector<Point>> contours;
      for (const auto& curve : curves) if (curve.closed) {
        auto contour = flatten_curve(curve); if (contour.size() >= 3) contours.push_back(std::move(contour));
      }
      if (contours.empty()) {
        if (intent.kind == core::GenerateModifierKind::triangulate) return {};
        std::vector<Point> open_points;
        for (const auto& curve : curves) {
          auto points = flatten_curve(curve);
          open_points.insert(open_points.end(), points.begin(), points.end());
        }
        unique_points(open_points);
        return result_from_curves(triangles_to_curves(open_points, delaunay(open_points)),
                                  max_output_segments);
      }
      if (intent.kind == core::GenerateModifierKind::triangulate) {
        std::size_t point_count{};
        for (const auto& contour : contours) point_count += contour.size();
        if (point_count > kMaxPoints) return {{}, true};
        std::vector<RegionRing> mesh;
        const auto rule = input.size() == 1 ? input.front().fill_rule : core::FillRule::even_odd;
        if (!triangulate_filled_rings(contours, rule, mesh, {})) return {{}, true};
        const auto limit = std::min(kMaxTriangles, max_output_segments / 3);
        if (mesh.size() > limit || intent.target_triangles > limit) return {{}, true};
        // Centroid splits preserve every edge and add two faces, never remove fill.
        // Stable mesh indices break equal-area ties deterministically.
        std::priority_queue<std::pair<double, std::size_t>> largest;
        const auto enqueue = [&](std::size_t index) {
          const auto& t = mesh[index];
          largest.emplace(std::abs(orientation(t[0], t[1], t[2])), index);
        };
        for (std::size_t index = 0; index < mesh.size(); ++index) enqueue(index);
        while (!largest.empty() && mesh.size() < intent.target_triangles) {
          if (limit - mesh.size() < 2 || point_count >= kMaxPoints) return {{}, true};
          const auto index = largest.top().second; largest.pop();
          const auto t = mesh[index];
          const Point center = add(t[0], mul(add(sub(t[1], t[0]), sub(t[2], t[0])), 1.0 / 3.0));
          mesh[index] = {t[0], t[1], center};
          mesh.push_back({t[1], t[2], center});
          mesh.push_back({t[2], t[0], center});
          ++point_count;
          enqueue(index); enqueue(mesh.size() - 2); enqueue(mesh.size() - 1);
        }
        std::vector<Curve> output;
        for (auto& triangle : mesh) output.push_back(linear_curve(std::move(triangle), true));
        auto result = result_from_curves(std::move(output), max_output_segments);
        if (input.size() == 1)
          for (auto& path : result.paths) path.source_index = 0;
        return result;
      } else {
        std::vector<Point> all; for (const auto& contour : contours) all.insert(all.end(), contour.begin(), contour.end());
        const auto x_bounds = std::ranges::minmax_element(all, {}, &Point::x);
        const auto y_bounds = std::ranges::minmax_element(all, {}, &Point::y);
        const double width = x_bounds.max->x - x_bounds.min->x;
        const double height = y_bounds.max->y - y_bounds.min->y;
        const double maximum_density = context.maximum_value ? std::clamp(context.maximum_value("delaunay.density", intent.delaunay_density), 0.0, 1.0) : intent.delaunay_density;
        const std::size_t target = std::clamp<std::size_t>(static_cast<std::size_t>(16 + maximum_density * 1500), 8, 1900);
        const double wanted_columns = std::round(std::sqrt(target * width / std::max(height, kEpsilon)));
        const std::size_t columns = static_cast<std::size_t>(std::clamp(
            wanted_columns, 2.0, static_cast<double>(target / 2)));
        const std::size_t rows = std::max<std::size_t>(2,
            static_cast<std::size_t>(std::round(static_cast<double>(target) / columns)));
        std::vector<Point> interior;
        for (std::size_t row = 0; row < rows; ++row) for (std::size_t column = 0; column < columns; ++column) {
          const double jx = random_signed(static_cast<int>(column), static_cast<int>(row), 0) * .225;
          const double jy = random_signed(static_cast<int>(row), static_cast<int>(column + 17), 0) * .225;
          const Point point{x_bounds.min->x + (column + .5 + jx) / columns * width,
                            y_bounds.min->y + (row + .5 + jy) / rows * height};
          if (!point_in_contours(point, contours)) continue;
          double influence = context.parameter_influence
              ? std::clamp(context.parameter_influence(
                    "delaunay.density", point,
                    static_cast<std::uint32_t>(row * columns + column)),
                           0.0, 1.0)
              : 1.0;
          if (context.parameter_value) {
            const auto value = context.parameter_value("delaunay.density", intent.delaunay_density, point, static_cast<std::uint32_t>(row * columns + column));
            influence = (16 + std::clamp(value.value, 0.0, 1.0) * 1500) / (16 + maximum_density * 1500) * std::clamp(value.mask, 0.0, 1.0);
          }
          const double selector = 0.5 + 0.5 * random_signed(
              static_cast<int>(column + 53), static_cast<int>(row + 97), 0);
          if (selector <= influence) interior.push_back(point);
        }
        std::vector<RegionRing> mesh;
        const auto rule = input.size() == 1 ? input.front().fill_rule : core::FillRule::even_odd;
        if (!constrained_delaunay(contours, rule, interior, mesh)) return {{}, true};
        if (mesh.size() > max_output_segments / 3) return {{}, true};
        std::vector<Curve> output;
        for (auto& triangle : mesh) output.push_back(linear_curve(std::move(triangle), true));
        auto result = result_from_curves(std::move(output), max_output_segments);
        if (input.size() == 1)
          for (auto& path : result.paths) path.source_index = 0;
        return result;
      }
    }
    case core::GenerateModifierKind::flow_trails:
      return flow_trails(curves, intent, max_output_segments, context);
    default: return {};
  }
}

}  // namespace vecto::geometry
