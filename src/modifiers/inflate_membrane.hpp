#pragma once
#include "inflate_path.hpp"
#include "vecto/core/point_population.hpp"
#include "../geometry/point_math.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core::inflate_detail {
using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::dot;
using geometry::point_math::cross;
inline constexpr double nodes[]{.1127016653792583, .5, .8872983346207417};
inline constexpr double weights[]{5.0 / 18.0, 4.0 / 9.0, 5.0 / 18.0};

inline std::array<Point, 4> cubic(const std::vector<Point>& p, std::size_t i) {
  const auto n = p.size(), j = (i + 1) % n;
  // A periodic cubic B-spline is C2 and stays inside its control hull. Font
  // segment boundaries are not interpolation pins or potential sharp corners.
  return {mul(add(add(p[(i+n-1)%n], mul(p[i],4)),p[j]),1.0/6),
          mul(add(mul(p[i],2),p[j]),1.0/3),
          mul(add(p[i],mul(p[j],2)),1.0/3),
          mul(add(add(p[i],mul(p[j],4)),p[(i+2)%n]),1.0/6)};
}
inline double cubic_area(std::array<Point, 4> p, Point origin) {
  for (auto& v : p) v = sub(v, origin);
  double area{};
  for (std::size_t q = 0; q < 3; ++q) {
    const double t = nodes[q], u = 1.0 - t;
    const auto at = add(add(mul(p[0], u*u*u), mul(p[1], 3*u*u*t)),
                        add(mul(p[2], 3*u*t*t), mul(p[3], t*t*t)));
    const auto tangent = add(add(mul(sub(p[1], p[0]), 3*u*u),
                                 mul(sub(p[2], p[1]), 6*u*t)), mul(sub(p[3], p[2]), 3*t*t));
    area += .5 * weights[q] * cross(at, tangent);
  }
  return area;
}

// Exact signed area AND gradient of the emitted C2 cubic skin. Three-point
// Gaussian integration is exact for the polynomial integrand, including holes.
inline double skin_area(const std::vector<Point>& p, std::vector<Point>& gradient) {
  gradient.assign(p.size(), {});
  const auto n = p.size();
  const auto origin = p.front();
  double area{};
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t indices[]{(i+n-1)%n, i, (i+1)%n, (i+2)%n};
    for (std::size_t q = 0; q < 3; ++q) {
      const double t = nodes[q], u = 1-t;
      const double basis[]{u*u*u/6, (3*t*t*t-6*t*t+4)/6,
                           (-3*t*t*t+3*t*t+3*t+1)/6, t*t*t/6};
      const double d[]{-.5*u*u, 1.5*t*t-2*t, -1.5*t*t+t+.5, .5*t*t};
      Point at{}, tangent{};
      for (std::size_t j = 0; j < 4; ++j) {
        const auto relative = sub(p[indices[j]], origin);
        at = add(at, mul(relative, basis[j])); tangent = add(tangent, mul(relative, d[j]));
      }
      const double w = .5 * weights[q];
      area += w * cross(at, tangent);
      for (std::size_t j = 0; j < 4; ++j) {
        auto& g = gradient[indices[j]];
        g.x += w * (basis[j]*tangent.y - d[j]*at.y);
        g.y += w * (d[j]*at.x - basis[j]*tangent.x);
      }
    }
  }
  return area;
}
using SkinOverlapMask = std::vector<std::vector<bool>>;
inline bool simple_skins(const std::vector<std::vector<Point>>& skins,
    const SkinOverlapMask& source_overlaps = {}, SkinOverlapMask* record_source_overlaps = nullptr) {
  // Check the emitted curves, including between solver nodes. An x-sorted broad
  // phase avoids an all-pairs test on the flattened skin in every solver step.
  struct Edge { Point a, b; double left, right, top, bottom; std::size_t skin, index, count; };
  std::vector<Edge> edges;
  std::vector<Point> outline;
  bool exhausted = false;
  const auto flatten = [&](auto&& self, std::array<Point, 4> curve, unsigned depth) -> void {
    if (outline.size() >= 32768) { exhausted = true; return; }
    const auto chord = sub(curve[3], curve[0]);
    const double length = std::hypot(chord.x, chord.y);
    const double error = std::max(std::abs(cross(sub(curve[1], curve[0]), chord)),
                                  std::abs(cross(sub(curve[2], curve[0]), chord)));
    const double first = dot(sub(curve[1],curve[0]), chord), second = dot(sub(curve[2],curve[0]), chord);
    const bool monotone = first >= 0 && second >= first && second <= dot(chord,chord);
    if (depth == 10 || (length > 1e-12 && error <= .01*length && monotone)) {
      outline.push_back(curve[0]); return;
    }
    const auto a = mul(add(curve[0], curve[1]), .5), b = mul(add(curve[1], curve[2]), .5);
    const auto c = mul(add(curve[2], curve[3]), .5), d = mul(add(a,b), .5), e = mul(add(b,c), .5);
    const auto mid = mul(add(d,e), .5);
    self(self, {curve[0],a,d,mid}, depth+1); self(self, {mid,e,c,curve[3]}, depth+1);
  };
  for (std::size_t c = 0; c < skins.size(); ++c) {
    const auto& p = skins[c]; outline.clear();
    for (std::size_t i = 0; i < p.size(); ++i) {
      if (!is_finite(p[i].x) || !is_finite(p[i].y)) return false;
      if (dot(sub(p[(i+1)%p.size()],p[i]),sub(p[(i+1)%p.size()],p[i])) <= 1e-20) return false;
      flatten(flatten, cubic(p, i), 0);
      if (exhausted) return false;
    }
    for (std::size_t i = 0; i < outline.size(); ++i) {
      const auto a = outline[i], b = outline[(i+1)%outline.size()];
      edges.push_back({a,b,std::min(a.x,b.x),std::max(a.x,b.x),std::min(a.y,b.y),std::max(a.y,b.y),c,i,outline.size()});
    }
  }
  std::ranges::sort(edges, {}, &Edge::left);
  for (std::size_t i = 0; i < edges.size(); ++i) {
    const auto& a = edges[i];
    for (std::size_t j = i+1; j < edges.size() && edges[j].left <= a.right; ++j) {
      const auto& b = edges[j];
      if ((!source_overlaps.empty() && source_overlaps[a.skin][b.skin]) ||
          b.top > a.bottom || b.bottom < a.top || (a.skin == b.skin &&
          ((a.index+1)%a.count == b.index || (b.index+1)%a.count == a.index))) continue;
      if (cross(sub(a.b,a.a), sub(b.a,a.a))*cross(sub(a.b,a.a), sub(b.b,a.a)) <= 0 &&
          cross(sub(b.b,b.a), sub(a.a,b.a))*cross(sub(b.b,b.a), sub(a.b,b.a)) <= 0) {
        if (!record_source_overlaps || a.skin == b.skin) return false;
        (*record_source_overlaps)[a.skin][b.skin] = true;
        (*record_source_overlaps)[b.skin][a.skin] = true;
      }
    }
  }
  return edges.size() >= 3;
}

} // namespace vecto::core::inflate_detail
