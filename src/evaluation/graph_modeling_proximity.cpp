#include "graph_modeling_proximity.hpp"
#include "graph_ray_roots.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace vecto::core {
namespace {
using Cubic = std::array<Point, 4>;

constexpr std::size_t kLeafPieces = 4;
constexpr int kCubicSamples = 16;
constexpr double kEpsilon = 1e-12;

Point minus(Point a, Point b) {
  return {a.x - b.x, a.y - b.y};
}
double dot(Point a, Point b) {
  return a.x * b.x + a.y * b.y;
}
Point normalized(Point a) {
  const double size = std::hypot(a.x, a.y);
  return size > kEpsilon ? Point{a.x / size, a.y / size} : Point{};
}
double squared_distance(Point a, Point b) {
  const Point d = minus(a, b);
  return dot(d, d);
}

Point cubic_point(const Cubic& c, double t) {
  const double u = 1. - t;
  const double a = u * u * u, b = 3. * u * u * t, d = 3. * u * t * t, e = t * t * t;
  return {a * c[0].x + b * c[1].x + d * c[2].x + e * c[3].x, a * c[0].y + b * c[1].y + d * c[2].y + e * c[3].y};
}
Point cubic_derivative(const Cubic& c, double t) {
  const double u = 1. - t;
  const double a = 3. * u * u, b = 6. * u * t, d = 3. * t * t;
  return {a * (c[1].x - c[0].x) + b * (c[2].x - c[1].x) + d * (c[3].x - c[2].x),
      a * (c[1].y - c[0].y) + b * (c[2].y - c[1].y) + d * (c[3].y - c[2].y)};
}
Point cubic_second_derivative(const Cubic& c, double t) {
  const double u = 1. - t;
  return {6. * (u * (c[2].x - 2. * c[1].x + c[0].x) + t * (c[3].x - 2. * c[2].x + c[1].x)),
      6. * (u * (c[2].y - 2. * c[1].y + c[0].y) + t * (c[3].y - 2. * c[2].y + c[1].y))};
}

struct Closest {
  double t{}, distance2{};
};

Closest closest_on_line(Point a, Point b, Point p) {
  const Point d = minus(b, a);
  const double size2 = dot(d, d);
  const double t = size2 > kEpsilon ? std::clamp(dot(minus(p, a), d) / size2, 0., 1.) : 0.;
  return {t, squared_distance({a.x + d.x * t, a.y + d.y * t}, p)};
}

// Newton steps on (B(t) - p) . B'(t) = 0, kept inside one sampling interval.
double refine(const Cubic& c, Point p, double t, double low, double high) {
  for (int step = 0; step < 8; ++step) {
    const Point offset = minus(cubic_point(c, t), p);
    const Point first = cubic_derivative(c, t);
    const double value = dot(offset, first);
    const double slope = dot(first, first) + dot(offset, cubic_second_derivative(c, t));
    if (slope <= kEpsilon) break;
    const double next = std::clamp(t - value / slope, low, high);
    if (std::abs(next - t) <= 1e-12) return next;
    t = next;
  }
  return t;
}

// Dense samples find every basin; each local minimum is then polished with Newton steps.
Closest closest_on_cubic(const Cubic& c, Point p) {
  std::array<double, kCubicSamples + 1> distances{};
  for (int i = 0; i <= kCubicSamples; ++i)
    distances[std::size_t(i)] = squared_distance(cubic_point(c, double(i) / kCubicSamples), p);
  Closest best{0., distances[0]};
  for (int i = 0; i <= kCubicSamples; ++i) {
    const auto at = std::size_t(i);
    const bool lower_left = i == 0 || distances[at] <= distances[at - 1];
    const bool lower_right = i == kCubicSamples || distances[at] <= distances[at + 1];
    if (!lower_left || !lower_right) continue;
    const double low = double(std::max(i - 1, 0)) / kCubicSamples;
    const double high = double(std::min(i + 1, kCubicSamples)) / kCubicSamples;
    const double sample_t = double(i) / kCubicSamples;
    double t = refine(c, p, sample_t, low, high);
    double distance2 = squared_distance(cubic_point(c, t), p);
    if (distance2 > distances[at]) {
      t = sample_t;
      distance2 = distances[at];
    }
    if (distance2 < best.distance2) best = {t, distance2};
  }
  return best;
}

// Parameters in (0, 1) where one coordinate of the cubic turns around.
std::vector<double> turning_parameters(const Cubic& c, bool y) {
  const auto v = [&](std::size_t i) { return y ? c[i].y : c[i].x; };
  // B'(t) / 3 = a t^2 + b t + k
  const double a = -v(0) + 3. * v(1) - 3. * v(2) + v(3);
  const double b = 2. * (v(0) - 2. * v(1) + v(2));
  const double k = v(1) - v(0);
  std::vector<double> roots;
  if (std::abs(a) <= kEpsilon) {
    if (std::abs(b) > kEpsilon) roots.push_back(-k / b);
  } else {
    const double discriminant = b * b - 4. * a * k;
    if (discriminant >= 0.) {
      const double root = std::sqrt(discriminant);
      roots.push_back((-b + root) / (2. * a));
      roots.push_back((-b - root) / (2. * a));
    }
  }
  std::erase_if(roots, [](double t) { return !(t > 0. && t < 1.); });
  std::ranges::sort(roots);
  return roots;
}

// Signed crossings of the ray from p towards +x, using the half-open rule on y so a
// ray through an anchor counts once.
int crossings(const Cubic& c, bool line, Point p) {
  int winding = 0;
  const auto count = [&](double t0, double t1, Point a, Point b) {
    int direction = 0;
    if (a.y <= p.y && p.y < b.y) direction = 1;
    else if (b.y <= p.y && p.y < a.y) direction = -1;
    if (!direction) return;
    double x{};
    if (line) {
      x = a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y);
    } else {
      // y is monotone on [t0, t1]: bisect for the crossing.
      double low = t0, high = t1;
      for (int step = 0; step < 52; ++step) {
        const double mid = .5 * (low + high);
        const bool below = cubic_point(c, mid).y < p.y;
        if (below == (direction > 0)) low = mid;
        else high = mid;
      }
      x = cubic_point(c, .5 * (low + high)).x;
    }
    if (x > p.x) winding += direction;
  };
  if (line) {
    count(0., 1., c[0], c[3]);
    return winding;
  }
  double previous = 0.;
  Point start = c[0];
  auto turns = turning_parameters(c, true);
  turns.push_back(1.);
  for (const double t : turns) {
    const Point end = t >= 1. ? c[3] : cubic_point(c, t);
    count(previous, t, start, end);
    previous = t;
    start = end;
  }
  return winding;
}

double box_distance2(Point low, Point high, Point p) {
  const double dx = std::max({low.x - p.x, 0., p.x - high.x});
  const double dy = std::max({low.y - p.y, 0., p.y - high.y});
  return dx * dx + dy * dy;
}

bool over_budget(std::size_t& work, std::size_t budget, std::string& error,
    std::string_view query = "Geometry Proximity") {
  if (++work <= budget) return false;
  error = std::string(query) + " exceeds the " + std::to_string(budget) + "-query-step budget.";
  return true;
}

constexpr double kRayMerge = 1e-7;

double cross(Point a, Point b) {
  return a.x * b.y - a.y * b.x;
}

// Unit direction of a segment at `t`. A retracted handle stops the curve at its end:
// look just inside the segment instead.
Point segment_tangent(const Cubic& c, bool line, double t) {
  if (line) return normalized(minus(c[3], c[0]));
  const Point tangent = normalized(cubic_derivative(c, t));
  if (tangent.x != 0. || tangent.y != 0.) return tangent;
  const double inner = t < .5 ? t + 1e-4 : t - 1e-4;
  return normalized(minus(cubic_point(c, std::max(t, inner)), cubic_point(c, std::min(t, inner))));
}

// True when the ray passes through the box within its [start, reach] distance range.
bool ray_meets_box(Point low, Point high, Point origin, Point direction, double start, double reach) {
  const auto clip = [&](double o, double d, double from, double to) {
    from -= kRayMerge;
    to += kRayMerge;
    if (std::abs(d) < 1e-14) return o >= from && o <= to;
    double a = (from - o) / d, b = (to - o) / d;
    if (a > b) std::swap(a, b);
    start = std::max(start, a);
    reach = std::min(reach, b);
    return start <= reach;
  };
  return clip(origin.x, direction.x, low.x, high.x) && clip(origin.y, direction.y, low.y, high.y);
}
} // namespace

GraphProximityIndex::GraphProximityIndex(const std::vector<geometry::ArcLengthTable>& tables,
    const std::vector<GraphProximityCurve>& curves, std::vector<GraphProximityMember> members)
    : tables_(&tables), members_(std::move(members)) {
  members_.resize(tables.size());
  for (std::size_t curve = 0; curve < curves.size(); ++curve) {
    const auto [member, contour_index] = curves[curve];
    if (member >= tables.size() || contour_index >= tables[member].contours.size()) continue;
    const auto& contour = tables[member].contours[contour_index];
    for (std::size_t segment = 0; segment < contour.segments.size(); ++segment) {
      const auto& source = contour.segments[segment];
      Piece piece;
      piece.cubic = source.cubic;
      piece.member = member;
      piece.contour = contour_index;
      piece.segment = segment;
      piece.curve = curve;
      piece.line = source.kind == geometry::ArcLengthSegmentKind::line;
      pieces_.push_back(piece);
    }
    if (contour.segments.empty()) continue;
    const Point last = contour.segments.back().cubic[3];
    const Point first = contour.segments.front().cubic[0];
    if (squared_distance(last, first) <= kEpsilon) continue;
    Piece chord;
    chord.cubic = {last, last, first, first};
    chord.member = member;
    chord.contour = contour_index;
    chord.curve = curve;
    chord.line = true;
    chord.chord = true;
    pieces_.push_back(chord);
  }
  // The control polygon bounds each segment conservatively.
  for (auto& piece : pieces_) {
    piece.low = piece.high = piece.cubic[0];
    for (const auto& q : piece.cubic) {
      piece.low = {std::min(piece.low.x, q.x), std::min(piece.low.y, q.y)};
      piece.high = {std::max(piece.high.x, q.x), std::max(piece.high.y, q.y)};
    }
  }
  nodes_.reserve(2 * pieces_.size() / kLeafPieces + 2);
  if (!pieces_.empty()) root_ = build(0, pieces_.size());
}

std::size_t GraphProximityIndex::build(std::size_t first, std::size_t end) {
  Node node;
  node.first = first;
  node.count = end - first;
  node.low = pieces_[first].low;
  node.high = pieces_[first].high;
  Point center_low{pieces_[first].low}, center_high{center_low};
  for (std::size_t i = first; i < end; ++i) {
    const auto& piece = pieces_[i];
    node.low = {std::min(node.low.x, piece.low.x), std::min(node.low.y, piece.low.y)};
    node.high = {std::max(node.high.x, piece.high.x), std::max(node.high.y, piece.high.y)};
    const Point center{.5 * (piece.low.x + piece.high.x), .5 * (piece.low.y + piece.high.y)};
    center_low = {std::min(center_low.x, center.x), std::min(center_low.y, center.y)};
    center_high = {std::max(center_high.x, center.x), std::max(center_high.y, center.y)};
  }
  const auto index = nodes_.size();
  nodes_.push_back(node);
  if (end - first <= kLeafPieces) return index;

  const bool split_y = center_high.y - center_low.y > center_high.x - center_low.x;
  const auto mid = first + (end - first) / 2;
  const auto begin = pieces_.begin();
  std::nth_element(begin + std::ptrdiff_t(first), begin + std::ptrdiff_t(mid), begin + std::ptrdiff_t(end),
      [split_y](const Piece& a, const Piece& b) {
        const double x = split_y ? a.low.y + a.high.y : a.low.x + a.high.x;
        const double z = split_y ? b.low.y + b.high.y : b.low.x + b.high.x;
        if (x != z) return x < z;
        return a.curve != b.curve ? a.curve < b.curve : a.segment < b.segment;
      });
  const auto left = build(first, mid);
  const auto right = build(mid, end);
  nodes_[index].left = left;
  nodes_[index].right = right;
  nodes_[index].count = 0;
  return index;
}

GraphProximityHit GraphProximityIndex::nearest(Point p, std::size_t& work, std::size_t budget,
    std::string& error) const {
  GraphProximityHit hit;
  double best = std::numeric_limits<double>::infinity();
  const Piece* best_piece = nullptr;
  double best_t{};
  const auto visit = [&](auto&& self, std::size_t n) -> void {
    if (!error.empty() || over_budget(work, budget, error)) return;
    const auto& node = nodes_[n];
    if (box_distance2(node.low, node.high, p) > best) return;
    if (node.count) {
      for (std::size_t i = node.first; i < node.first + node.count; ++i) {
        const auto& piece = pieces_[i];
        if (piece.chord) continue;
        if (over_budget(work, budget, error)) return;
        const auto closest = piece.line
            ? closest_on_line(piece.cubic[0], piece.cubic[3], p)
            : closest_on_cubic(piece.cubic, p);
        const bool earlier = best_piece &&
            (piece.curve != best_piece->curve ? piece.curve < best_piece->curve : piece.segment < best_piece->segment);
        if (closest.distance2 < best || (closest.distance2 == best && earlier)) {
          best = closest.distance2;
          best_piece = &piece;
          best_t = closest.t;
        }
      }
      return;
    }
    const double left = box_distance2(nodes_[node.left].low, nodes_[node.left].high, p);
    const double right = box_distance2(nodes_[node.right].low, nodes_[node.right].high, p);
    self(self, left <= right ? node.left : node.right);
    self(self, left <= right ? node.right : node.left);
  };
  if (root_ != none) visit(visit, root_);
  if (!error.empty() || !best_piece) return hit;

  const auto& piece = *best_piece;
  hit.curve = piece.curve;
  hit.distance = std::sqrt(best);
  if (piece.line) {
    const Point a = piece.cubic[0], b = piece.cubic[3];
    hit.position = {a.x + (b.x - a.x) * best_t, a.y + (b.y - a.y) * best_t};
  } else {
    hit.position = cubic_point(piece.cubic, best_t);
  }
  hit.tangent = segment_tangent(piece.cubic, piece.line, best_t);
  hit.factor = geometry::normalized_length_at_parameter((*tables_)[piece.member], piece.contour, piece.segment, best_t);
  return hit;
}

bool GraphProximityIndex::inside(Point p, std::size_t& work, std::size_t budget, std::string& error) const {
  std::vector<int> winding(members_.size());
  const auto visit = [&](auto&& self, std::size_t n) -> void {
    if (!error.empty() || over_budget(work, budget, error)) return;
    const auto& node = nodes_[n];
    if (p.y < node.low.y || p.y > node.high.y || node.high.x <= p.x) return;
    if (!node.count) {
      self(self, node.left);
      self(self, node.right);
      return;
    }
    for (std::size_t i = node.first; i < node.first + node.count; ++i) {
      const auto& piece = pieces_[i];
      if (!members_[piece.member].filled_region) continue;
      if (p.y < piece.low.y || p.y > piece.high.y || piece.high.x <= p.x) continue;
      if (over_budget(work, budget, error)) return;
      winding[piece.member] += crossings(piece.cubic, piece.line, p);
    }
  };
  if (root_ != none) visit(visit, root_);
  if (!error.empty()) return false;
  for (std::size_t member = 0; member < members_.size(); ++member) {
    if (!members_[member].filled_region) continue;
    const int count = winding[member];
    if (members_[member].fill_rule == FillRule::even_odd ? count % 2 != 0 : count != 0) return true;
  }
  return false;
}

std::vector<GraphRayHit> GraphProximityIndex::ray(Point origin, Point direction, double start, double reach,
    bool nearest_only, std::size_t& work, std::size_t budget, std::string& error) const {
  constexpr std::string_view label = "Geometry Raycast";
  struct Found {
    const Piece* piece{};
    double t{}, distance{};
    Point position;
  };
  std::vector<Found> found;
  // With `nearest_only`, nothing farther than the best hit so far can still win.
  double limit = reach;

  const auto test = [&](const Piece& piece) {
    std::array<double, 4> side{};
    for (std::size_t i = 0; i < side.size(); ++i) side[i] = cross(minus(piece.cubic[i], origin), direction);
    GraphRayParameters parameters;
    if (piece.line) {
      const double divisor = side[0] - side[3];
      if (std::abs(divisor) > kEpsilon) {
        const double t = side[0] / divisor;
        if (t >= -1e-10 && t <= 1. + 1e-10) parameters.push_back(std::clamp(t, 0., 1.));
      }
    } else {
      parameters = graph_ray_cubic_roots(side);
    }
    for (const double t : parameters) {
      const Point a = piece.cubic[0], b = piece.cubic[3];
      const Point position = piece.line
          ? Point{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}
          : cubic_point(piece.cubic, t);
      const double distance = dot(minus(position, origin), direction);
      if (distance <= start || distance > limit + kRayMerge) continue;
      found.push_back({&piece, t, std::min(distance, reach), position});
      if (nearest_only) limit = std::min(limit, distance);
    }
  };
  const auto visit = [&](auto&& self, std::size_t n) -> void {
    if (!error.empty() || over_budget(work, budget, error, label)) return;
    const auto& node = nodes_[n];
    if (!ray_meets_box(node.low, node.high, origin, direction, start, limit)) return;
    if (!node.count) {
      self(self, node.left);
      self(self, node.right);
      return;
    }
    for (std::size_t i = node.first; i < node.first + node.count; ++i) {
      const auto& piece = pieces_[i];
      if (piece.chord || !ray_meets_box(piece.low, piece.high, origin, direction, start, limit)) continue;
      if (over_budget(work, budget, error, label)) return;
      test(piece);
    }
  };
  if (root_ != none) visit(visit, root_);
  if (!error.empty()) return {};

  std::ranges::sort(found, [](const Found& a, const Found& b) {
    if (a.distance != b.distance) return a.distance < b.distance;
    if (a.piece->curve != b.piece->curve) return a.piece->curve < b.piece->curve;
    return a.piece->segment < b.piece->segment;
  });
  std::vector<GraphRayHit> hits;
  for (const auto& entry : found) {
    const auto& piece = *entry.piece;
    // Hits are sorted by distance, so a duplicate of this curve's crossing is among the last few.
    bool duplicate{};
    for (auto earlier = hits.rbegin(); earlier != hits.rend(); ++earlier) {
      if (entry.distance - earlier->distance >= kRayMerge) break;
      duplicate = duplicate || earlier->curve == piece.curve;
    }
    if (duplicate) continue;
    GraphRayHit hit;
    hit.position = entry.position;
    hit.tangent = segment_tangent(piece.cubic, piece.line, entry.t);
    hit.distance = entry.distance;
    hit.factor = geometry::normalized_length_at_parameter((*tables_)[piece.member], piece.contour, piece.segment, entry.t);
    hit.curve = piece.curve;
    hit.segment = piece.segment;
    hits.push_back(hit);
    if (nearest_only) break;
  }
  return hits;
}
} // namespace vecto::core
