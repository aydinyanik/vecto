#include "image_trace_fit.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::geometry::image_trace_detail {
namespace {
using core::Point;
using point_math::dot;
using point_math::sub;
double distance_squared(Point p, Point a, Point b) {
  const auto ab = sub(b, a);
  const auto length = dot(ab, ab);
  const auto t = length > 0 ? std::clamp(dot(sub(p, a), ab)/length, 0.0, 1.0) : 0;
  const Point d{p.x-a.x-t*ab.x, p.y-a.y-t*ab.y};
  return dot(d, d);
}
using Sample = BoundarySample;

std::vector<bool> corners(const Chain& chain, double angle) {
  const auto n = chain.crossings.size();
  std::vector<double> score(n+1);
  std::vector<bool> result(n+1);
  const auto point = [&](std::ptrdiff_t i) {
    if (chain.closed) i = (i%std::ptrdiff_t(n)+std::ptrdiff_t(n))%std::ptrdiff_t(n);
    return chain.points[std::size_t(i)];
  };
  const auto turn = [&](std::size_t i, std::size_t window) {
    const auto before = sub(point(std::ptrdiff_t(i)), point(std::ptrdiff_t(i)-std::ptrdiff_t(window)));
    const auto after = sub(point(std::ptrdiff_t(i)+std::ptrdiff_t(window)), point(std::ptrdiff_t(i)));
    const auto length = std::sqrt(dot(before, before)*dot(after, after));
    return length > 0 ? std::acos(std::clamp(dot(before, after)/length, -1., 1.)) : 0.;
  };
  const auto window = std::max<std::size_t>(1, std::min<std::size_t>(4, n/8));
  for (std::size_t i = chain.closed ? 0 : 1; i < n; ++i) {
    const auto w = chain.closed ? window : std::min({window, i, n-i});
    const auto wide = chain.closed ? 2*w : std::min({2*w, i, n-i});
    const auto small_turn = turn(i, w), large_turn = turn(i, wide);
    // A corner's turn persists across scales. Smooth curvature grows with the
    // window instead; a single ninety-degree pixel step is not a shape corner.
    if (small_turn >= angle && large_turn <= small_turn*1.45+.08)
      score[i] = small_turn;
  }
  for (std::size_t i = 0; i < n; ++i) if (score[i] > 0) {
    result[i] = true;
    for (int offset = -int(window/2); offset <= int(window/2); ++offset) {
      auto j = std::ptrdiff_t(i)+offset;
      if (chain.closed) j = (j%std::ptrdiff_t(n)+std::ptrdiff_t(n))%std::ptrdiff_t(n);
      if (j < 0 || j >= std::ptrdiff_t(n)) continue;
      if (score[std::size_t(j)] > score[i]+1e-9 ||
          (std::abs(score[std::size_t(j)]-score[i]) < 1e-9 && std::size_t(j) < i)) result[i] = false;
    }
  }
  if (!chain.closed) result.front() = result.back() = true;
  return result;
}
bool in_corridor(const Chain& chain, Point p, std::size_t first, std::size_t last) {
  const auto n = chain.crossings.size();
  for (auto i = first; i <= last; ++i) {
    if (!chain.closed && i >= n) break;
    const auto edge = i%n;
    // A digitized boundary has half-pixel uncertainty even at zero fitting
    // error. Keep thin features inside that open corridor, away from centers.
    const auto radius = std::max(.49, chain.crossings[edge].tolerance);
    if (distance_squared(p, chain.points[edge], chain.points[edge+1]) <= radius*radius) return true;
  }
  return false;
}
Point corner_position(const Chain& chain, const std::vector<bool>& fixed, std::size_t vertex) {
  const auto n = chain.crossings.size();
  const auto original = chain.points[vertex];
  // Shared multi-color junctions must retain a single common position.
  if (!chain.closed && (vertex == 0 || vertex == n)) return original;
  const auto support = [&](bool before) {
    std::vector<Point> points;
    for (std::size_t step = 1; step <= std::min<std::size_t>(8, n-1); ++step) {
      if (!chain.closed && (before ? step > vertex : vertex+step > n)) break;
      const auto edge = before ? (vertex+n-step)%n : (vertex+step-1)%n;
      const auto joint = before ? (edge+1)%n : edge;
      if (step > 1 && fixed[joint]) break;
      // The sample touching the tip can mix both edges of a sharp corner.
      if (step > 1) points.push_back(chain.crossings[edge].position);
    }
    Point mean{}, direction{};
    if (points.size() < 2) return std::array<Point, 2>{mean, direction};
    for (const auto p : points) { mean.x += p.x; mean.y += p.y; }
    mean.x /= double(points.size()); mean.y /= double(points.size());
    double xx{}, xy{}, yy{};
    for (const auto p : points) { const auto d = sub(p, mean); xx += d.x*d.x; xy += d.x*d.y; yy += d.y*d.y; }
    const auto angle = .5*std::atan2(2*xy, xx-yy);
    direction = {std::cos(angle), std::sin(angle)};
    return std::array<Point, 2>{mean, direction};
  };
  const auto a = support(true), b = support(false);
  const auto cross = [](Point p, Point q) { return p.x*q.y-p.y*q.x; };
  const auto denominator = cross(a[1], b[1]);
  if (std::abs(denominator) < .2) return original;
  const auto t = cross(sub(b[0], a[0]), b[1])/denominator;
  const Point intersection{a[0].x+t*a[1].x, a[0].y+t*a[1].y};
  const auto shift = sub(intersection, original);
  return dot(shift, shift) <= .75*.75 ? intersection : original;
}
std::vector<Sample> reconstruct(Chain& chain, double angle) {
  const auto n = chain.crossings.size();
  auto fixed = corners(chain, angle);
  if (chain.closed) {
    const auto first = std::find(fixed.begin(), fixed.begin()+std::ptrdiff_t(n), true);
    const auto offset = first == fixed.begin()+std::ptrdiff_t(n) ? 0 : std::size_t(first-fixed.begin());
    std::rotate(chain.points.begin(), chain.points.begin()+std::ptrdiff_t(offset), chain.points.end()-1);
    chain.points.back() = chain.points.front();
    std::rotate(chain.crossings.begin(), chain.crossings.begin()+std::ptrdiff_t(offset), chain.crossings.end());
    std::rotate(fixed.begin(), fixed.begin()+std::ptrdiff_t(offset), fixed.end()-1);
  }
  std::vector<Sample> samples;
  samples.reserve(n*2+1);
  for (std::size_t i = 0; i < n; ++i) {
    const auto& c = chain.crossings[i];
    const auto error = std::hypot(c.tolerance, c.uncertainty);
    if (fixed[i]) samples.push_back({corner_position(chain, fixed, i), error, 0, i, true});
    samples.push_back({c.position, error, c.uncertainty, i, false});
  }
  if (chain.closed) { auto last = samples.front(); last.edge = n; samples.push_back(last); }
  else samples.push_back({chain.points.back(), samples.back().error, 0, n-1, true});
  const auto original = samples;
  const auto count = samples.size()-(chain.closed ? 1 : 0);
  // Remove sampling-frequency zigzags before curve fitting. Corners/junctions
  // are pinned; measured subpixel crossings receive much less regularization.
  for (unsigned pass = 0; pass < 2; ++pass) {
    auto next = samples;
    for (std::size_t i = 0; i < count; ++i) {
      if (samples[i].corner) continue;
      const auto before = samples[(i+count-1)%count].position, after = samples[(i+1)%count].position;
      const auto p = samples[i].position;
      const auto weight = samples[i].uncertainty > 0 ? .25 : .0625;
      Point q{p.x+weight*(before.x-2*p.x+after.x), p.y+weight*(before.y-2*p.y+after.y)};
      const auto displacement = sub(q, original[i].position);
      const auto length = std::hypot(displacement.x, displacement.y);
      if (length > .35) q = {original[i].position.x+.35*displacement.x/length,
                            original[i].position.y+.35*displacement.y/length};
      const auto edge = samples[i].edge;
      const auto first = edge ? edge-1 : (chain.closed ? n-1 : 0);
      const auto last = !edge && chain.closed ? n+1 : edge+1;
      if (!in_corridor(chain, q, first, last)) q = original[i].position;
      next[i].position = q;
    }
    if (chain.closed) next.back().position = next.front().position;
    samples = std::move(next);
  }
  return samples;
}
} // namespace

std::vector<BoundarySample> reconstruct_chain(Chain& chain, double corner_angle) {
  auto samples = reconstruct(chain, corner_angle*std::numbers::pi/180);
  std::vector<BoundarySample> distinct;
  distinct.reserve(samples.size());
  for (const auto& sample : samples) {
    if (!distinct.empty() && dot(sub(sample.position, distinct.back().position),
                                 sub(sample.position, distinct.back().position)) < 1e-12) {
      distinct.back().error = std::min(distinct.back().error, sample.error);
      distinct.back().corner = distinct.back().corner || sample.corner;
    } else distinct.push_back(sample);
  }
  return distinct;
}

core::Point boundary_tangent(const std::vector<BoundarySample>& samples, std::size_t index,
                             bool backwards, bool closed) {
  const auto count = samples.size()-1;
  const auto center = samples[index].position;
  double s2{}, s3{}, s4{};
  Point r1{}, r2{}, fallback{};
  // A local quadratic derivative is much less sensitive to individual pixel
  // steps than an adjacent-sample tangent; it also accounts for arc curvature.
  for (const int direction : {-1, 1}) {
    if (samples[index].corner && direction != (backwards ? -1 : 1)) continue;
    auto previous = center;
    double length{};
    for (std::size_t step = 1; step <= std::min<std::size_t>(8, count); ++step) {
      auto j = std::ptrdiff_t(index)+direction*std::ptrdiff_t(step);
      if (closed) j = (j%std::ptrdiff_t(count)+std::ptrdiff_t(count))%std::ptrdiff_t(count);
      else if (j < 0 || j > std::ptrdiff_t(count)) break;
      const auto& sample = samples[std::size_t(j)];
      const auto delta = sub(sample.position, center), edge = sub(sample.position, previous);
      length += std::hypot(edge.x, edge.y); previous = sample.position;
      const auto s = direction*length, square = s*s;
      s2 += square; s3 += square*s; s4 += square*square;
      r1.x += s*delta.x; r1.y += s*delta.y;
      r2.x += square*delta.x; r2.y += square*delta.y;
      fallback.x += direction*delta.x; fallback.y += direction*delta.y;
      if (sample.corner || length >= 8) break;
    }
  }
  const auto determinant = s2*s4-s3*s3;
  auto tangent = determinant > 1e-12 ? Point{(r1.x*s4-r2.x*s3)/determinant,
                                            (r1.y*s4-r2.y*s3)/determinant} : fallback;
  if (dot(tangent, fallback) <= 0 || dot(tangent, tangent) < 1e-20) tangent = fallback;
  return backwards ? Point{-tangent.x, -tangent.y} : tangent;
}
} // namespace vecto::geometry::image_trace_detail
