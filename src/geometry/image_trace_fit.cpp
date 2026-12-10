#include "image_trace_fit.hpp"
#include "point_math.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace vecto::geometry::image_trace_detail {
namespace {
using core::Point;
using point_math::dot;
using point_math::sub;
Point unit(Point p) {
  const auto length = std::hypot(p.x, p.y);
  return length > 1e-12 ? Point{p.x/length, p.y/length} : Point{};
}
Point evaluate(const FittedPencilCubic& c, double t) {
  const auto s = 1-t;
  return {s*s*s*c.start.x+3*s*s*t*c.control1.x+3*s*t*t*c.control2.x+t*t*t*c.end.x,
          s*s*s*c.start.y+3*s*s*t*c.control1.y+3*s*t*t*c.control2.y+t*t*t*c.end.y};
}
double distance_squared(Point p, Point a, Point b) {
  const auto delta = sub(b, a);
  const auto length = dot(delta, delta);
  const auto t = length > 0 ? std::clamp(dot(sub(p, a), delta)/length, 0., 1.) : 0.;
  const Point residual{p.x-a.x-t*delta.x, p.y-a.y-t*delta.y};
  return dot(residual, residual);
}
struct Span final { Segment segment; std::size_t first{}, last{}; };
struct Error final { double ratio{}; std::size_t split{}; };

class Fitter final {
 public:
  Fitter(const Chain& chain, const std::vector<BoundarySample>& points)
      : chain_(chain), points_(points), closed_(chain.closed) {
    samples_.reserve(points.size()); weights_.reserve(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
      samples_.push_back({.position = points[i].position, .pressure = 1});
      const auto a = points[i ? i-1 : i].position;
      const auto b = points[std::min(i+1, points.size()-1)].position;
      // Arc-length weighting avoids favoring dense horizontal/vertical raster
      // samples. Tight local detail keeps its own error weight, regardless of area.
      weights_.push_back(std::clamp(std::hypot(b.x-a.x, b.y-a.y)*.5, .1, 2.) /
                         (points[i].error*points[i].error));
    }
  }

  std::vector<Span> fit() {
    std::vector<Span> result;
    std::size_t begin{};
    for (std::size_t i = 1; i < points_.size(); ++i) {
      if (points_[i].corner || i+1 == points_.size()) {
        fit_span(begin, i, result); begin = i;
      }
    }
    // Fit complete smooth spans first, then remove unnecessary split anchors.
    // Balanced passes bound repeat work; every merge is rechecked against the
    // original reconstructed samples, not against an already simplified curve.
    const auto passes = 2*std::bit_width(std::max<std::size_t>(2, result.size()));
    bool cycle_changed{};
    for (int pass = 0; pass < passes && result.size() > 1; ++pass) {
      std::vector<Span> next;
      next.reserve(result.size());
      std::size_t i{};
      if (pass%2) { next.push_back(result.front()); ++i; }
      for (; i < result.size(); ++i) {
        if (i+1 < result.size() && !points_[result[i].last].corner) {
          const auto& a = result[i]; const auto& b = result[i+1];
          const auto start = a.segment.line ? sub(a.segment.end, a.segment.start)
                                            : sub(a.segment.control1, a.segment.start);
          const auto end = b.segment.line ? sub(b.segment.start, b.segment.end)
                                          : sub(b.segment.control2, b.segment.end);
          if (auto merged = candidate(a.first, b.last, {start, end}, nullptr)) {
            next.push_back(*merged); ++i; cycle_changed = true; continue;
          }
        }
        next.push_back(result[i]);
      }
      result = std::move(next);
      if (pass%2) { if (!cycle_changed) break; cycle_changed = false; }
    }
    return result;
  }

 private:
  Error error(const PencilCubicCandidate& candidate, std::size_t first, bool early_exit) const {
    const auto& c = candidate.cubic;
    const auto& u = candidate.parameters;
    Error result{0, first+(u.size()-1)/2};
    const auto record = [&](double value, std::size_t index) {
      if (!std::isfinite(value)) value = std::numeric_limits<double>::infinity();
      if (value > result.ratio) { result.ratio = value; result.split = index; }
    };
    for (std::size_t i = 0; i < u.size(); ++i) {
      const auto& sample = points_[first+i];
      const auto residual = sub(evaluate(c, u[i]), sample.position);
      record(dot(residual, residual)/(sample.error*sample.error), first+i);
      if (i+1 < u.size()) {
        const auto& next = points_[first+i+1];
        const auto limit = std::min(sample.error, next.error);
        // Ordered correspondence makes the reverse check linear. The previous
        // implementation scanned an entire pixel chain for each curve sample,
        // then imposed a second, inconsistent raw-staircase error constraint.
        std::array<Point, 5> curve{evaluate(c, u[i]), {}, {}, {}, evaluate(c, u[i+1])};
        for (std::size_t k = 1; k < 4; ++k) {
          curve[k] = evaluate(c, std::lerp(u[i], u[i+1], .25*double(k)));
          record(distance_squared(curve[k], sample.position, next.position)/(limit*limit), first+i);
        }
        if (!clears_pixel_centres(curve, first+i)) record(4, first+i);
      }
      if (early_exit && result.ratio > 1) break;
    }
    return result;
  }

  std::optional<Span> candidate(std::size_t first, std::size_t last,
      std::array<Point, 2> tangents, std::size_t* split) const {
    const auto a = points_[first].position, b = points_[last].position;
    const auto delta = sub(b, a), direction = unit(delta);
    const bool straight_tangents = dot(unit(tangents[0]), direction) > 1-1e-8 &&
                                   dot(unit(tangents[1]), direction) < -1+1e-8;
    if (dot(delta, delta) > 1e-12 &&
        ((points_[first].corner && points_[last].corner) || straight_tangents)) {
      PencilCubicCandidate line{{a, {a.x+delta.x/3, a.y+delta.y/3},
          {b.x-delta.x/3, b.y-delta.y/3}, b, 0, last-first}, {}};
      line.parameters.reserve(last-first+1);
      bool ordered = true;
      for (auto i = first; i <= last; ++i) {
        const auto t = std::clamp(dot(sub(points_[i].position, a), delta)/dot(delta, delta), 0., 1.);
        if (!line.parameters.empty() && t < line.parameters.back()) ordered = false;
        line.parameters.push_back(t);
      }
      if (ordered && error(line, first, true).ratio <= 1) return Span{{a, {}, {}, b, true}, first, last};
    }
    const auto fitted = fit_pencil_cubic_candidate(
        std::span<const PencilSample>(samples_).subspan(first, last-first+1), tangents,
        std::span<const double>(weights_).subspan(first, last-first+1));
    if (!fitted) return {};
    const auto checked = error(*fitted, first, split == nullptr);
    if (split) *split = checked.split;
    if (checked.ratio > 1) return {};
    const auto& c = fitted->cubic;
    return Span{{c.start, c.control1, c.control2, c.end, false}, first, last};
  }

  void fit_span(std::size_t first, std::size_t last, std::vector<Span>& result) const {
    std::vector<std::pair<std::size_t, std::size_t>> pending{{first, last}};
    while (!pending.empty()) {
      const auto [begin, end] = pending.back(); pending.pop_back();
      if (begin >= end) continue;
      const std::array<Point, 2> tangents{boundary_tangent(points_, begin, false, closed_),
                                         boundary_tangent(points_, end, true, closed_)};
      auto split = begin+(end-begin)/2;
      if (auto fitted = candidate(begin, end, tangents, &split)) {
        result.push_back(*fitted); continue;
      }
      if (end == begin+1) {
        // A terminal interval is reconstructed subpixel data, never a fallback
        // dumping all the raw pixel corners of a rejected long span.
        const auto a = points_[begin].position, b = points_[end].position;
        auto length = std::hypot(b.x-a.x, b.y-a.y)/3;
        const auto ta = unit(tangents[0]), tb = unit(tangents[1]);
        bool emitted{};
        for (unsigned retry = 0; retry < 10; ++retry, length *= .5) {
          PencilCubicCandidate c{{a, {a.x+length*ta.x, a.y+length*ta.y},
              {b.x+length*tb.x, b.y+length*tb.y}, b, 0, 1}, {0, 1}};
          if (error(c, begin, true).ratio <= 1) {
            result.push_back({{a, c.cubic.control1, c.cubic.control2, b, false}, begin, end});
            emitted = true; break;
          }
        }
        if (!emitted) result.push_back({{a, {}, {}, b, true}, begin, end});
        continue;
      }
      // Keep refinement logarithmically bounded even when the worst sample is
      // beside an endpoint. No resolution-dependent mandatory chunk boundaries.
      const auto margin = std::max<std::size_t>(1, (end-begin)/4);
      split = std::clamp(split, begin+margin, end-margin);
      pending.push_back({split, end}); pending.push_back({begin, split});
    }
  }
  // Curve Error is measured from reconstructed samples, which may themselves sit
  // almost half a pixel from the digitized edge. The curve must still not cross
  // the native pixel centres on either side of nearby hard unit edges, or small
  // smooth features (e.g. a radius-10 disc merged into two cubics) change their
  // raster classification. Corner estimates may move off the edge; spans
  // touching them are exempt.
  bool clears_pixel_centres(const std::array<Point, 5>& curve, std::size_t index) const {
    const auto& a = points_[index]; const auto& b = points_[index+1];
    if (a.corner || b.corner) return true;
    constexpr double clearance = 1./64;
    const auto n = chain_.crossings.size();
    const auto first = closed_ ? a.edge+n-1 : (a.edge ? a.edge-1 : 0);
    const auto last = closed_ ? b.edge+n+1 : b.edge+1;
    for (auto i = first; i <= last; ++i) {
      if (!closed_ && i >= n) break;
      const auto p = chain_.points[i%n], q = chain_.points[i%n+1];
      const Point middle{(p.x+q.x)*.5, (p.y+q.y)*.5}, d = sub(q, p);
      // Measured antialias coverage moves the crossing toward a centre whose
      // classification is then genuinely ambiguous; only hard edges constrain.
      const auto offset = sub(chain_.crossings[i%n].position, middle);
      if (dot(offset, offset) > 1e-12) continue;
      for (const double side : {-.5, .5}) {
        const Point centre{middle.x-side*d.y, middle.y+side*d.x};
        for (std::size_t k = 0; k+1 < curve.size(); ++k)
          if (distance_squared(centre, curve[k], curve[k+1]) < clearance*clearance) return false;
      }
    }
    return true;
  }
  const Chain& chain_;
  const std::vector<BoundarySample>& points_;
  bool closed_{};
  std::vector<PencilSample> samples_;
  std::vector<double> weights_;
};
} // namespace

void fit_chain(Chain& chain, double corner_angle) {
  chain.fitted.clear();
  if (chain.points.size() < 2 || chain.crossings.empty()) return;
  const auto samples = reconstruct_chain(chain, corner_angle);
  if (samples.size() < 2) return;
  for (const auto& span : Fitter(chain, samples).fit()) chain.fitted.push_back(span.segment);
}
} // namespace vecto::geometry::image_trace_detail
