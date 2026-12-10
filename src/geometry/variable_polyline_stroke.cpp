#include "variable_polyline_stroke.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace vecto::geometry {
namespace {

using core::Point;
using point_math::add;
using point_math::cross;
using point_math::dot;
using point_math::length;
using point_math::mul;
using point_math::sub;

constexpr double kEpsilon = 1e-9;
constexpr double kRoundStep = std::numbers::pi / 16.0;

Point unit(Point value) {
  const double magnitude = length(value);
  return magnitude > kEpsilon ? mul(value, 1.0 / magnitude) : Point{};
}
Point left_normal(Point direction) { return {-direction.y, direction.x}; }

// Intersection of segments a0-a1 and b0-b1 (or of their lines when `lines`).
std::optional<Point> intersection(Point a0, Point a1, Point b0, Point b1, bool lines) {
  const Point r = sub(a1, a0), s = sub(b1, b0);
  const double denominator = cross(r, s);
  if (std::abs(denominator) <= 1e-12) return std::nullopt;
  const double t = cross(sub(b0, a0), s) / denominator;
  const double u = cross(sub(b0, a0), r) / denominator;
  if (!lines && (t < 0.0 || t > 1.0 || u < 0.0 || u > 1.0)) return std::nullopt;
  return add(a0, mul(r, t));
}

// One side (+1 left, -1 right) of a run of vertices, in run order.
std::vector<Point> offset_side(std::span<const WidthVertex> run, bool closed, double side,
                               core::StrokeJoin join, double miter_limit) {
  const std::size_t count = run.size();
  const std::size_t edges = closed ? count : count - 1;
  std::vector<Point> normals(edges);
  for (std::size_t e = 0; e < edges; ++e)
    normals[e] = mul(left_normal(unit(sub(run[(e + 1) % count].point, run[e].point))), side);
  const auto offset = [&](std::size_t vertex, std::size_t edge) {
    return add(run[vertex].point, mul(normals[edge], run[vertex].half_width));
  };
  std::vector<Point> output;
  const auto append = [&](Point point) {
    if (output.empty() || length(sub(point, output.back())) > kEpsilon) output.push_back(point);
  };
  for (std::size_t i = 0; i < count; ++i) {
    if (!closed && i == 0) { append(offset(0, 0)); continue; }
    if (!closed && i + 1 == count) { append(offset(i, edges - 1)); continue; }
    const std::size_t in = (i + edges - 1) % edges, out = i % edges;
    const std::size_t previous = (i + count - 1) % count, next = (i + 1) % count;
    const Point a = offset(i, in), b = offset(i, out);
    const Point a0 = offset(previous, in), b1 = offset(next, out);
    const Point incoming = unit(sub(run[i].point, run[previous].point));
    const Point outgoing = unit(sub(run[next].point, run[i].point));
    const double turn = cross(incoming, outgoing) * side;
    if (length(sub(a, b)) <= kEpsilon) { append(a); continue; }
    if (turn > 0.0) {
      // Inner side: clip where the offset edges cross, else pivot through the vertex.
      if (const auto clipped = intersection(a0, a, b, b1, false)) append(*clipped);
      else { append(a); append(run[i].point); append(b); }
      continue;
    }
    const double angle = std::atan2(std::abs(cross(incoming, outgoing)), dot(incoming, outgoing));
    const auto miter = intersection(a0, a, b, b1, true);
    if (angle < kRoundStep && miter) { append(*miter); continue; }
    if (join == core::StrokeJoin::miter && miter &&
        length(sub(*miter, run[i].point)) <= miter_limit * run[i].half_width) {
      append(*miter); continue;
    }
    append(a);
    if (join == core::StrokeJoin::round) {
      const double start = std::atan2(a.y - run[i].point.y, a.x - run[i].point.x);
      const double end = std::atan2(b.y - run[i].point.y, b.x - run[i].point.x);
      double sweep = end - start;
      while (sweep > std::numbers::pi) sweep -= 2.0 * std::numbers::pi;
      while (sweep < -std::numbers::pi) sweep += 2.0 * std::numbers::pi;
      const int steps = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / kRoundStep)));
      for (int step = 1; step < steps; ++step) {
        const double theta = start + sweep * step / steps;
        append(add(run[i].point, mul({std::cos(theta), std::sin(theta)}, run[i].half_width)));
      }
    }
    append(b);
  }
  if (closed && output.size() > 1 && length(sub(output.front(), output.back())) <= kEpsilon)
    output.pop_back();
  return output;
}

}  // namespace

std::vector<std::vector<Point>> variable_polyline_stroke(
    std::span<const WidthVertex> source, core::StrokeJoin join, double miter_limit,
    double minimum_half_width) {
  std::vector<std::vector<Point>> result;
  const std::size_t count = source.size();
  if (count < 2) return result;
  // Thin stretches end in points rather than hairlines.
  std::vector<WidthVertex> contour(source.begin(), source.end());
  for (auto& vertex : contour)
    if (!(vertex.half_width > std::max(minimum_half_width, kEpsilon))) vertex.half_width = 0.0;
  const auto zero = [&](std::size_t i) { return contour[i].half_width <= 0.0; };
  const auto first_zero = [&] {
    for (std::size_t i = 0; i < count; ++i) if (zero(i)) return i;
    return count;
  }();
  if (first_zero == count) {
    // A ring: the left side plus the reversed right side bounds the band.
    auto left = offset_side(contour, true, 1.0, join, miter_limit);
    auto right = offset_side(contour, true, -1.0, join, miter_limit);
    std::ranges::reverse(right);
    if (left.size() >= 3) result.push_back(std::move(left));
    if (right.size() >= 3) result.push_back(std::move(right));
    return result;
  }
  // Open runs between zero-width vertices, each closed through both sides.
  std::vector<WidthVertex> run;
  for (std::size_t step = 1; step <= count; ++step) {
    const std::size_t i = (first_zero + step) % count;
    if (run.empty()) run.push_back(contour[(i + count - 1) % count]);
    run.push_back(contour[i]);
    if (!zero(i)) continue;
    if (run.size() > 2) {  // Two zero-width ends alone enclose nothing.
      auto polygon = offset_side(run, false, 1.0, join, miter_limit);
      auto right = offset_side(run, false, -1.0, join, miter_limit);
      polygon.insert(polygon.end(), right.rbegin(), right.rend());
      if (polygon.size() >= 3) result.push_back(std::move(polygon));
    }
    run.clear();
  }
  return result;
}

}  // namespace vecto::geometry
