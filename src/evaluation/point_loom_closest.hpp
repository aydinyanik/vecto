#pragma once

#include "vecto/core/evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <queue>

namespace vecto::core::loom_detail {

using Cubic = std::array<Point, 4>;
inline Point mix(Point a, Point b, double t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }
inline Point difference(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
inline double dot(Point a, Point b) { return a.x * b.x + a.y * b.y; }
inline Point sample(const Cubic& c, double t) {
  return mix(mix(mix(c[0], c[1], t), mix(c[1], c[2], t), t),
             mix(mix(c[1], c[2], t), mix(c[2], c[3], t), t), t);
}
inline Rect hull(const Cubic& c) {
  double x = c[0].x, y = c[0].y, right = x, bottom = y;
  for (auto p : c) {
    x = std::min(x, p.x); y = std::min(y, p.y);
    right = std::max(right, p.x); bottom = std::max(bottom, p.y);
  }
  return {x, y, right - x, bottom - y};
}
inline double size_squared(Rect r) { return r.width * r.width + r.height * r.height; }
inline double separation_squared(Rect a, Rect b) {
  const double x = std::max({0.0, a.x - b.x - b.width, b.x - a.x - a.width});
  const double y = std::max({0.0, a.y - b.y - b.height, b.y - a.y - a.height});
  return x * x + y * y;
}

inline double chord_radius(const Cubic& c) {
  const auto direction = difference(c[3], c[0]);
  const double length = dot(direction, direction);
  double radius{};
  for (const auto point : {c[1], c[2]}) {
    const double t = length > 0 ? std::clamp(dot(difference(point, c[0]), direction) / length, 0.0, 1.0) : 0;
    const auto delta = difference(point, mix(c[0], c[3], t));
    radius = std::max(radius, std::hypot(delta.x, delta.y));
  }
  return radius;
}

// World-space control hull BVH. Sources, including multiple contours and nested
// generated results, are indexed once per Loom evaluation, not once per pair.
struct CurveTree final {
  struct Node {
    Cubic cubic{};
    Rect bounds{};
    int left{-1}, right{-1};
    bool linear{};
    std::size_t order{};
  };
  std::vector<Node> nodes;
  int root{-1};

  void add(Cubic cubic, bool linear) {
    if (!linear && chord_radius(cubic) <= 32 * std::numeric_limits<double>::epsilon() *
        std::max(1.0, std::sqrt(size_squared(hull(cubic))))) {
      // Collinear controls inside the chord describe the same line locus even
      // when authored as a cubic with nonuniform parameter speed.
      linear = true;
      cubic[1] = mix(cubic[0], cubic[3], 1.0 / 3);
      cubic[2] = mix(cubic[0], cubic[3], 2.0 / 3);
    }
    nodes.push_back({cubic, hull(cubic), -1, -1, linear, nodes.size()});
  }
  int build(std::size_t first, std::size_t end) {
    if (end - first == 1) return static_cast<int>(first);
    Rect bounds = nodes[first].bounds;
    for (auto i = first + 1; i < end; ++i) {
      const auto b = nodes[i].bounds;
      const double x = std::min(bounds.x, b.x), y = std::min(bounds.y, b.y);
      bounds = {x, y, std::max(bounds.x + bounds.width, b.x + b.width) - x,
                     std::max(bounds.y + bounds.height, b.y + b.height) - y};
    }
    const auto middle = first + (end - first) / 2;
    std::nth_element(nodes.begin() + first, nodes.begin() + middle, nodes.begin() + end,
        [&](const auto& a, const auto& b) {
          const double x = bounds.width >= bounds.height
              ? a.bounds.x + a.bounds.width * .5 : a.bounds.y + a.bounds.height * .5;
          const double y = bounds.width >= bounds.height
              ? b.bounds.x + b.bounds.width * .5 : b.bounds.y + b.bounds.height * .5;
          return x != y ? x < y : a.order < b.order;
        });
    const int left = build(first, middle), right = build(middle, end);
    const int index = static_cast<int>(nodes.size());
    nodes.push_back({{}, bounds, left, right, false, std::min(nodes[left].order, nodes[right].order)});
    return index;
  }
  void finish() {
    if (!nodes.empty()) root = build(0, nodes.size());
  }
};

struct Piece final {
  Cubic cubic{};
  Rect bounds{};
  int node{-1}; // Subdivided leaves retain their original segment for refinement.
  bool linear{};
  double first{}, last{1.0};
};
inline Piece piece(const CurveTree& tree, int index) {
  const auto& n = tree.nodes[index];
  return {n.cubic, n.bounds, index, n.linear};
}
inline bool branch(const CurveTree& tree, const Piece& p) {
  return p.node >= 0 && tree.nodes[p.node].left >= 0;
}
inline std::array<Piece, 2> split(const CurveTree& tree, const Piece& p) {
  if (branch(tree, p)) {
    const auto& n = tree.nodes[p.node];
    return {piece(tree, n.left), piece(tree, n.right)};
  }
  const auto& c = p.cubic;
  const auto a = mix(c[0], c[1], .5), b = mix(c[1], c[2], .5), d = mix(c[2], c[3], .5);
  const auto e = mix(a, b, .5), f = mix(b, d, .5), m = mix(e, f, .5);
  const Cubic left{c[0], a, e, m}, right{m, f, d, c[3]};
  const double middle = (p.first + p.last) * .5;
  return {Piece{left, hull(left), p.node, p.linear, p.first, middle},
          Piece{right, hull(right), p.node, p.linear, middle, p.last}};
}

// The chord query supplies parameters, not flattened attachment positions.
// Sampling the original/subdivided Beziers keeps every result on its curve.
struct ChordParameters final { double s{}, t{}; bool centered{}; };
inline ChordParameters chord_parameters(const Cubic& a, const Cubic& b) {
  const auto u = difference(a[3], a[0]), v = difference(b[3], b[0]), r = difference(a[0], b[0]);
  const double uu = dot(u, u), vv = dot(v, v), uv = dot(u, v), ur = dot(u, r), vr = dot(v, r);
  double s{}, t{};
  bool centered{};
  if (uu <= 1e-24) t = vv <= 1e-24 ? 0 : std::clamp(vr / vv, 0.0, 1.0);
  else if (vv <= 1e-24) s = std::clamp(-ur / uu, 0.0, 1.0);
  else {
    const double cross = u.x * v.y - u.y * v.x;
    if (std::abs(cross) <= 32 * std::numeric_limits<double>::epsilon() * std::sqrt(uu * vv)) {
      // Every point in the projected overlap is equally near. Center that
      // overlap rather than choosing an endpoint through cancellation in uu*vv-uv*uv.
      const double start = -ur / uu, end = start + uv / uu;
      const double first = std::max(0.0, std::min(start, end));
      const double last = std::min(1.0, std::max(start, end));
      s = first <= last ? (first + last) * .5 : std::clamp((start + end) * .5, 0.0, 1.0);
      centered = first < last;
    } else {
      // The cross-product form avoids subtracting almost equal squared lengths.
      s = std::clamp((v.x * r.y - v.y * r.x) / cross, 0.0, 1.0);
    }
    t = (uv * s + vr) / vv;
    if (t < 0) { t = 0; s = std::clamp(-ur / uu, 0.0, 1.0); }
    else if (t > 1) { t = 1; s = std::clamp((uv - ur) / uu, 0.0, 1.0); }
  }
  return {s, t, centered};
}

inline double chord_lower_squared(const Cubic& a, const Cubic& b) {
  const auto chord = chord_parameters(a, b);
  const auto delta = difference(mix(a[0], a[3], chord.s), mix(b[0], b[3], chord.t));
  const double distance = std::hypot(delta.x, delta.y);
  // The convex control hull is contained in a capsule around the endpoint chord.
  // Unlike axis-aligned boxes, this bound is exact for parallel straight spans
  // and tightens quadratically under subdivision for curved spans.
  const double roundoff = 64 * std::numeric_limits<double>::epsilon() *
      std::max({1.0, distance, std::sqrt(size_squared(hull(a))), std::sqrt(size_squared(hull(b)))});
  const double lower = std::max(0.0, distance - chord_radius(a) - chord_radius(b) - roundoff);
  return lower * lower;
}

struct CurveSample final { Point position, tangent, curvature; };
inline CurveSample differential(const Cubic& c, double t) {
  const auto a = difference(c[1], c[0]), b = difference(c[2], c[1]), d = difference(c[3], c[2]);
  const auto tangent = mix(mix(a, b, t), mix(b, d, t), t);
  const auto curvature = mix(difference(b, a), difference(d, b), t);
  return {sample(c, t), {3 * tangent.x, 3 * tangent.y}, {6 * curvature.x, 6 * curvature.y}};
}

// Distance-only subdivision can leave large tangential position errors, causing
// visible stepping as a source moves. Refine on the original cubics so artificial
// subdivision boundaries never constrain an attachment. Projected, safeguarded
// Newton steps handle curve endpoints and degenerate/parallel tangents as well.
inline std::optional<std::pair<double, double>> refine_parameters(
    const Cubic& a, const Cubic& b, double s, double t, std::size_t& work_left) {
  for (int iteration = 0; iteration < 48; ++iteration) {
    if (!work_left) return {};
    --work_left;
    const auto u = differential(a, s), v = differential(b, t);
    const auto delta = difference(u.position, v.position);
    const double distance = dot(delta, delta), g0 = dot(delta, u.tangent), g1 = -dot(delta, v.tangent);
    const bool fixed_s = (s == 0 && g0 >= 0) || (s == 1 && g0 <= 0);
    const bool fixed_t = (t == 0 && g1 >= 0) || (t == 1 && g1 <= 0);
    const double h0 = dot(u.tangent, u.tangent) + dot(delta, u.curvature);
    const double h1 = dot(v.tangent, v.tangent) - dot(delta, v.curvature);
    const double cross = fixed_s || fixed_t ? 0 : -dot(u.tangent, v.tangent);
    const double diagonal_s = fixed_s ? 1 : h0, diagonal_t = fixed_t ? 1 : h1;
    const double gradient_s = fixed_s ? 0 : g0, gradient_t = fixed_t ? 0 : g1;
    const double determinant = diagonal_s * diagonal_t - cross * cross;
    const double descent_s = -gradient_s / std::max({std::abs(h0), dot(u.tangent, u.tangent), 1e-24});
    const double descent_t = -gradient_t / std::max({std::abs(h1), dot(v.tangent, v.tangent), 1e-24});
    double ds = descent_s, dt = descent_t;
    if (diagonal_s > 0 && diagonal_t > 0 && determinant > 1e-12 * diagonal_s * diagonal_t) {
      ds = (cross * gradient_t - diagonal_t * gradient_s) / determinant;
      dt = (cross * gradient_s - diagonal_s * gradient_t) / determinant;
    }
    const double scale = std::max({1.0, std::abs(ds) * 4, std::abs(dt) * 4});
    ds /= scale; dt /= scale;
    if (g0 * (std::clamp(s + ds, 0.0, 1.0) - s) +
        g1 * (std::clamp(t + dt, 0.0, 1.0) - t) >= 0) {
      ds = descent_s; dt = descent_t;
    }
    bool advanced{};
    for (int attempt = 0; attempt < 16; ++attempt) {
      if (!work_left) return {};
      --work_left;
      const double next_s = std::clamp(s + ds, 0.0, 1.0), next_t = std::clamp(t + dt, 0.0, 1.0);
      if (std::max(std::abs(next_s - s), std::abs(next_t - t)) <= 1e-13) return std::pair{s, t};
      const auto next_delta = difference(sample(a, next_s), sample(b, next_t));
      if (dot(next_delta, next_delta) <= distance + 2e-4 * (g0 * (next_s - s) + g1 * (next_t - t))) {
        s = next_s; t = next_t; advanced = true; break;
      }
      ds *= .5; dt *= .5;
    }
    if (!advanced) break;
  }
  return std::pair{s, t};
}

inline std::optional<std::pair<Point, Point>> closest(
    const CurveTree& a, const CurveTree& b, double tolerance, std::size_t& work_left) {
  if (a.root < 0 || b.root < 0) return {};
  struct Pair { Piece a, b; double lower{}; std::size_t order{}; };
  const auto later = [](const Pair& a, const Pair& b) {
    return a.lower != b.lower ? a.lower > b.lower : a.order > b.order;
  };
  std::priority_queue<Pair, std::vector<Pair>, decltype(later)> pending(later);
  double best = std::numeric_limits<double>::infinity();
  std::optional<std::pair<Point, Point>> result;
  std::pair<std::size_t, std::size_t> best_segments{};
  double best_center{};
  bool best_centered{};
  std::size_t order{};
  const auto tie_slack = [&] { return 64 * std::numeric_limits<double>::epsilon() * std::max(1.0, best); };
  const auto push = [&](Piece left, Piece right) {
    double lower = separation_squared(left.bounds, right.bounds);
    if (!branch(a, left) && !branch(b, right))
      lower = std::max(lower, chord_lower_squared(left.cubic, right.cubic));
    if (lower <= best + tie_slack()) pending.push({left, right, lower, order++});
  };
  push(piece(a, a.root), piece(b, b.root));
  while (!pending.empty()) {
    const auto pair = pending.top(); pending.pop();
    // Visit equally close original segment pairs too; tree traversal order can
    // change while moving a source and must not decide between tied attachments.
    if (pair.lower > best + tie_slack()) break;
    if (!work_left) return {}; // No stale/partially qualified attachments.
    --work_left;
    const bool a_branch = branch(a, pair.a), b_branch = branch(b, pair.b);
    if (!a_branch && !b_branch) {
      const auto chord = chord_parameters(pair.a.cubic, pair.b.cubic);
      std::optional<std::pair<double, double>> parameters = std::pair{
          pair.a.first + (pair.a.last - pair.a.first) * chord.s,
          pair.b.first + (pair.b.last - pair.b.first) * chord.t};
      const auto& original_a = a.nodes[pair.a.node].cubic;
      const auto& original_b = b.nodes[pair.b.node].cubic;
      if (!pair.a.linear || !pair.b.linear)
        parameters = refine_parameters(original_a, original_b, parameters->first, parameters->second, work_left);
      if (!parameters) return {};
      const auto points = std::pair{sample(original_a, parameters->first), sample(original_b, parameters->second)};
      const auto delta = difference(points.first, points.second);
      const double distance = dot(delta, delta);
      const auto segments = std::pair{a.nodes[pair.a.node].order, b.nodes[pair.b.node].order};
      const double center = (parameters->first - .5) * (parameters->first - .5) +
                            (parameters->second - .5) * (parameters->second - .5);
      const bool centered = chord.centered && pair.a.linear && pair.b.linear;
      if (!result || distance < best - tie_slack() ||
          (std::abs(distance - best) <= tie_slack() &&
           ((centered && !best_centered) || (centered == best_centered &&
            (segments < best_segments || (segments == best_segments && center < best_center)))))) {
        best = distance; result = points; best_segments = segments; best_center = center;
        best_centered = centered;
      }
      if ((pair.a.linear && pair.b.linear) ||
          std::sqrt(best) - std::sqrt(pair.lower) <= tolerance) continue;
    }
    if (a_branch || (!b_branch && size_squared(pair.a.bounds) >= size_squared(pair.b.bounds))) {
      for (const auto& child : split(a, pair.a)) push(child, pair.b);
    } else {
      for (const auto& child : split(b, pair.b)) push(pair.a, child);
    }
  }
  return result;
}

}  // namespace vecto::core::loom_detail
