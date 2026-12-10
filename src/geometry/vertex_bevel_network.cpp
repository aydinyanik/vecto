#include "vertex_bevel_network.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace vecto::geometry::vertex_bevel {
namespace {
using core::Point;
using point_math::add;
using point_math::sub;
using point_math::mul;
using point_math::dot;
using point_math::cross;
using point_math::length;
using point_math::lerp;
constexpr std::size_t kBudget = 100000, kPairBudget = 4000000;

struct Segment final {
  std::size_t source{}, contour{}, segment{}, element{};
  std::vector<double> cuts{0, 1};
};
struct Chord final {
  std::size_t segment{};
  Point a, b, low, high;
  double start{}, end{};
};

const ArcLengthSegment& curve(const Network& net, const Segment& segment) {
  return net.tables[segment.source].contours[segment.contour].segments[segment.segment];
}
Point position(const ArcLengthSegment& segment, double t) {
  const auto& p = segment.cubic;
  return segment.kind == ArcLengthSegmentKind::line ? lerp(p[0], p[3], t) :
      point_math::cubic_point(p[0], p[1], p[2], p[3], t);
}
Point derivative(const ArcLengthSegment& segment, double t) {
  const auto& p = segment.cubic;
  return segment.kind == ArcLengthSegmentKind::line ? sub(p[3], p[0]) :
      point_math::cubic_derivative(p[0], p[1], p[2], p[3], t);
}

bool flatten(const ArcLengthSegment& segment, std::size_t index, std::vector<Chord>& chords) {
  // Fixed local-space tolerance makes topology independent of view zoom/quality.
  constexpr double tolerance = .01;
  auto flat = [](const std::array<Point, 4>& p) {
    const auto axis = sub(p[3], p[0]);
    const auto span = length(axis);
    return span <= kJoinTolerance ? length(sub(p[1], p[0])) + length(sub(p[2], p[0])) <= kJoinTolerance :
        std::max(std::abs(cross(axis, sub(p[1], p[0]))), std::abs(cross(axis, sub(p[2], p[0])))) <= tolerance * span &&
        dot(sub(p[1], p[0]), axis) >= 0 && dot(sub(p[2], p[1]), axis) >= 0 && dot(sub(p[3], p[2]), axis) >= 0;
  };
  auto emit = [&](const std::array<Point, 4>& p, double start, double end) {
    if (chords.size() >= kBudget) return false;
    chords.push_back({index, p[0], p[3],
        {std::min(p[0].x, p[3].x) - tolerance, std::min(p[0].y, p[3].y) - tolerance},
        {std::max(p[0].x, p[3].x) + tolerance, std::max(p[0].y, p[3].y) + tolerance}, start, end});
    return true;
  };
  if (segment.kind == ArcLengthSegmentKind::line) return emit(segment.cubic, 0, 1);
  return point_math::subdivide_cubic(segment.cubic, 0, 24, false, flat, emit);
}

void intersect(const Network& net, const Chord& a, const Chord& b, std::vector<Segment>& segments) {
  if (a.segment == b.segment && (a.end == b.start || b.end == a.start)) return;
  const auto da = sub(a.b, a.a), db = sub(b.b, b.a), offset = sub(b.a, a.a);
  const auto determinant = cross(da, db);
  const auto& ca = curve(net, segments[a.segment]);
  const auto& cb = curve(net, segments[b.segment]);
  if (std::abs(determinant) <= 1e-12 * length(da) * length(db)) {
    // Exact overlapping straight branches share their boundary points. Duplicates
    // are removed after splitting, so a tiled grid has one edge per shared wall.
    if (ca.kind != ArcLengthSegmentKind::line || cb.kind != ArcLengthSegmentKind::line) return;
    const auto project = [&](Point p, const Chord& target) {
      const auto d = sub(target.b, target.a);
      const auto denominator = dot(d, d);
      if (denominator <= 1e-20) return;
      const auto t = dot(sub(p, target.a), d) / denominator;
      if (t >= 0 && t <= 1 && length(sub(p, lerp(target.a, target.b, t))) <= kJoinTolerance)
        segments[target.segment].cuts.push_back(std::lerp(target.start, target.end, t));
    };
    project(a.a, b); project(a.b, b); project(b.a, a); project(b.b, a);
    return;
  }
  const auto u = cross(offset, db) / determinant, v = cross(offset, da) / determinant;
  // Expanded seeds allow endpoint-on-curve junctions when the endpoint is a
  // little off the flattened chord. Newton below accepts only a real curve hit.
  const double margin_a = .02 / std::max(length(da), .02), margin_b = .02 / std::max(length(db), .02);
  if (u < -margin_a || u > 1 + margin_a || v < -margin_b || v > 1 + margin_b) return;
  auto ta = std::lerp(a.start, a.end, std::clamp(u, 0.0, 1.0));
  auto tb = std::lerp(b.start, b.end, std::clamp(v, 0.0, 1.0));
  for (unsigned step = 0; step < 16; ++step) {
    const auto residual = sub(position(ca, ta), position(cb, tb));
    if (length(residual) < 1e-9) break;
    const auto va = derivative(ca, ta), vb = derivative(cb, tb);
    const auto divisor = cross(va, vb);
    if (std::abs(divisor) <= 1e-12 * length(va) * length(vb)) return;
    ta -= cross(residual, vb) / divisor;
    tb -= cross(residual, va) / divisor;
    if (ta < -1e-8 || ta > 1 + 1e-8 || tb < -1e-8 || tb > 1 + 1e-8) return;
    ta = std::clamp(ta, 0.0, 1.0); tb = std::clamp(tb, 0.0, 1.0);
  }
  if (length(sub(position(ca, ta), position(cb, tb))) > kJoinTolerance * .25 ||
      (a.segment == b.segment && std::abs(ta - tb) < 1e-7)) return;
  segments[a.segment].cuts.push_back(ta);
  segments[b.segment].cuts.push_back(tb);
}
} // namespace

Network build_network(const std::vector<core::CanonicalPath>& input, core::EvaluationQuality quality) {
  Network net;
  const auto fail = [&]() -> Network {
    net.edges.clear(); net.nodes.clear();
    net.warning = "Vertex Bevel exceeded its curve/intersection budget or requires finite geometry; source is shown";
    return std::move(net);
  };
  std::size_t count{};
  for (const auto& path : input) {
    count += path.elements.size();
    if (count > kBudget) return fail();
    for (const auto& element : path.elements)
      for (int p = 0; p < point_math::control_point_count(element.verb); ++p) {
        const auto point = element.points[static_cast<std::size_t>(p)];
        if (!point_math::finite_point(point) || std::abs(point.x) > 1e12 || std::abs(point.y) > 1e12) return fail();
      }
    net.tables.push_back(build_arc_length_table(path, quality));
  }
  std::vector<Segment> segments;
  std::vector<Chord> chords;
  for (std::size_t s = 0; s < input.size(); ++s) {
    std::size_t element = 0;
    for (std::size_t c = 0; c < net.tables[s].contours.size(); ++c) {
      if (element < input[s].elements.size() && input[s].elements[element].verb == core::PathVerb::move) ++element;
      const auto& contour = net.tables[s].contours[c];
      for (std::size_t i = 0; i < contour.segments.size(); ++i) {
        segments.push_back({s, c, i, std::min(element++, input[s].elements.size() - 1)});
        if (!flatten(contour.segments[i], segments.size() - 1, chords)) return fail();
      }
      while (element < input[s].elements.size() && input[s].elements[element].verb != core::PathVerb::move) ++element;
    }
  }
  std::ranges::stable_sort(chords, {}, [](const Chord& chord) { return chord.low.x; });
  std::size_t comparisons{}, cut_count = segments.size() * 2;
  for (std::size_t a = 0; a < chords.size(); ++a)
    for (std::size_t b = a + 1; b < chords.size() && chords[b].low.x <= chords[a].high.x; ++b) {
      if (++comparisons > kPairBudget) return fail();
      if (chords[b].low.y <= chords[a].high.y && chords[b].high.y >= chords[a].low.y) {
        const auto before = segments[chords[a].segment].cuts.size() + segments[chords[b].segment].cuts.size();
        intersect(net, chords[a], chords[b], segments);
        cut_count += segments[chords[a].segment].cuts.size() + segments[chords[b].segment].cuts.size() - before;
        if (cut_count > kBudget * 8) return fail();
      }
    }

  using Cell = std::pair<std::int64_t, std::int64_t>;
  std::map<Cell, std::vector<std::size_t>> cells;
  const auto node = [&](Point p) {
    const Cell cell{static_cast<std::int64_t>(std::floor(p.x / kJoinTolerance)),
                    static_cast<std::int64_t>(std::floor(p.y / kJoinTolerance))};
    for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y)
      if (const auto found = cells.find({cell.first + x, cell.second + y}); found != cells.end())
        for (const auto index : found->second)
          if (length(sub(net.nodes[index].point, p)) <= kJoinTolerance) return index;
    const auto index = net.nodes.size();
    cells[cell].push_back(index); net.nodes.push_back({p, {}});
    return index;
  };
  std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> duplicates;
  for (auto& segment : segments) {
    std::ranges::sort(segment.cuts);
    const auto unique = std::ranges::unique(segment.cuts, [](double a, double b) { return std::abs(a - b) < 1e-9; });
    segment.cuts.erase(unique.begin(), unique.end());
    const auto& table = net.tables[segment.source];
    const auto& contour = table.contours[segment.contour];
    const auto& source = curve(net, segment);
    for (std::size_t i = 1; i < segment.cuts.size(); ++i) {
      const auto start = normalized_length_at_parameter(table, segment.contour, segment.segment, segment.cuts[i - 1]);
      const auto end = normalized_length_at_parameter(table, segment.contour, segment.segment, segment.cuts[i]);
      const auto span = (end - start) * contour.length;
      if (span <= kJoinTolerance) continue;
      const auto a = node(position(source, segment.cuts[i - 1])), b = node(position(source, segment.cuts[i]));
      auto& candidates = duplicates[{std::min(a, b), std::max(a, b)}];
      const auto same = [&](std::size_t index) {
        if (++comparisons > kPairBudget) return false;
        const auto& edge = net.edges[index];
        // Compare interior curve samples as well as endpoints: two arcs can
        // connect the same nodes without being the same branch.
        for (const auto fraction : {.25, .5, .75}) {
          const auto old = edge.nodes[0] == a ? fraction : 1 - fraction;
          const auto p = path_coordinate_at(table, segment.contour, std::lerp(start, end, fraction)).point;
          const auto q = path_coordinate_at(net.tables[edge.source], edge.contour, std::lerp(edge.start, edge.end, old)).point;
          if (length(sub(p, q)) > kJoinTolerance) return false;
        }
        return true;
      };
      const bool duplicate = std::ranges::any_of(candidates, same);
      if (comparisons > kPairBudget) return fail();
      if (duplicate) continue;
      if (net.edges.size() >= kBudget) return fail();
      const auto index = net.edges.size(); candidates.push_back(index);
      net.edges.push_back({segment.source, segment.contour, segment.segment, segment.element, {a, b}, start, end, span,
                           segment.cuts[i - 1], segment.cuts[i]});
      net.nodes[a].arms.push_back(index * 2); net.nodes[b].arms.push_back(index * 2 + 1);
    }
  }
  return net;
}

double arm_coordinate(const Edge& edge, std::size_t arm, double cut) {
  const double fraction = edge.length > 0 ? cut / edge.length : 0;
  return std::lerp(edge.start, edge.end, arm % 2 ? 1 - fraction : fraction);
}

core::Point arm_tangent(const Network& network, std::size_t arm, double cut) {
  const auto& edge = network.edges[arm / 2];
  const auto& source = network.tables[edge.source].contours[edge.contour].segments[edge.segment];
  const auto t = arm % 2 ? edge.parameter_end : edge.parameter_start;
  auto tangent = cut > 0 ? path_tangent_at(network.tables[edge.source], edge.contour, arm_coordinate(edge, arm, cut)) :
      derivative(source, t);
  if (length(tangent) <= 1e-12)
    tangent = derivative(source, std::clamp(t + (arm % 2 ? -1 : 1) * 1e-5, edge.parameter_start, edge.parameter_end));
  const auto norm = point_math::length(tangent);
  return norm > 1e-12 ? point_math::mul(tangent, (arm % 2 ? -1 : 1) / norm) : core::Point{};
}
} // namespace vecto::geometry::vertex_bevel
