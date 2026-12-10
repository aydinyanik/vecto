#include "vecto/core/envelope_path_projection.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {
namespace {
constexpr std::size_t kSegmentBudget = std::size_t{1} << 20;
constexpr std::array<double, 7> kProbes{0.125, 0.25, 0.375, 0.5, 0.625, 0.75, 0.875};

Point lerp(Point a, Point b, double t) noexcept { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }
Point cubic_at(const std::array<Point, 4>& c, double t) noexcept {
  const double s = 1 - t, a = s * s * s, b = 3 * s * s * t, d = 3 * s * t * t, e = t * t * t;
  return {a * c[0].x + b * c[1].x + d * c[2].x + e * c[3].x, a * c[0].y + b * c[1].y + d * c[2].y + e * c[3].y};
}

class Projector final {
 public:
  Projector(const ProjectiveTransform& h, double tolerance, CanonicalPath& out) : h_(h), tolerance_(tolerance), out_(out) {}
  [[nodiscard]] std::optional<Point> map(Point p) const noexcept { return h_.in_front(p) ? h_.map(p) : std::nullopt; }
  bool emit(PathVerb verb, std::array<Point, 3> points) {
    if (++segments_ > kSegmentBudget) return false;
    out_.elements.push_back({verb, points});
    const std::size_t count = verb == PathVerb::cubic ? 3 : verb == PathVerb::close ? 0 : 1;
    for (std::size_t i = 0; i < count; ++i) include(points[i]);
    return true;
  }
  void include(Point p) noexcept {
    if (first_) { lo_ = hi_ = p; first_ = false; return; }
    lo_ = {std::min(lo_.x, p.x), std::min(lo_.y, p.y)};
    hi_ = {std::max(hi_.x, p.x), std::max(hi_.y, p.y)};
  }
  // The Hermite image of source cubic `c` (end points `a`, `d` already mapped), split until it
  // holds the exact image within the tolerance.
  bool cubic(const std::array<Point, 4>& c, Point a, Point d, std::size_t depth) {
    const auto da = h_.differential(c[0], {c[1].x - c[0].x, c[1].y - c[0].y});
    const auto dd = h_.differential(c[3], {c[3].x - c[2].x, c[3].y - c[2].y});
    if (!da || !dd) return false;
    const std::array<Point, 4> image{a, Point{a.x + da->x, a.y + da->y}, Point{d.x - dd->x, d.y - dd->y}, d};
    bool within = true;
    for (const double t : kProbes) {
      const auto exact = map(cubic_at(c, t));
      if (!exact) return false;
      const auto fitted = cubic_at(image, t);
      if (std::hypot(exact->x - fitted.x, exact->y - fitted.y) > tolerance_) { within = false; break; }
    }
    if (within || depth >= kEnvelopeProjectionMaxDepth) return emit(PathVerb::cubic, {image[1], image[2], image[3]});
    // De Casteljau at the midpoint.
    const Point p01 = lerp(c[0], c[1], .5), p12 = lerp(c[1], c[2], .5), p23 = lerp(c[2], c[3], .5);
    const Point p012 = lerp(p01, p12, .5), p123 = lerp(p12, p23, .5), mid = lerp(p012, p123, .5);
    const auto m = map(mid);
    return m && cubic({c[0], p01, p012, mid}, a, *m, depth + 1) && cubic({mid, p123, p23, c[3]}, *m, d, depth + 1);
  }
  [[nodiscard]] std::size_t segments() const noexcept { return segments_; }
  [[nodiscard]] Rect bounds() const noexcept { return first_ ? Rect{} : Rect{lo_.x, lo_.y, hi_.x - lo_.x, hi_.y - lo_.y}; }

 private:
  const ProjectiveTransform& h_;
  double tolerance_;
  CanonicalPath& out_;
  std::size_t segments_{};
  Point lo_{}, hi_{};
  bool first_{true};
};
}  // namespace

std::optional<CanonicalPath> project_envelope_path(const CanonicalPath& source, const ProjectiveTransform& homography, double tolerance,
                                                   std::size_t* segments) {
  if (!(tolerance > 0) || !std::isfinite(tolerance)) return std::nullopt;
  CanonicalPath out;
  out.fill_rule = source.fill_rule;
  out.elements.reserve(source.elements.size());
  Projector projector(homography, tolerance, out);
  Point current{}, start{}, mapped_current{}, mapped_start{};
  for (const auto& element : source.elements) {
    switch (element.verb) {
      case PathVerb::move: {
        const auto p = projector.map(element.points[0]);
        if (!p || !projector.emit(PathVerb::move, {*p, {}, {}})) return std::nullopt;
        current = start = element.points[0];
        mapped_current = mapped_start = *p;
        break;
      }
      case PathVerb::line: {
        const auto p = projector.map(element.points[0]);
        if (!p || !projector.emit(PathVerb::line, {*p, {}, {}})) return std::nullopt;
        current = element.points[0];
        mapped_current = *p;
        break;
      }
      case PathVerb::quadratic:
      case PathVerb::cubic: {
        // A quadratic is raised to the cubic with the same curve.
        const std::array<Point, 4> c = element.verb == PathVerb::cubic
            ? std::array<Point, 4>{current, element.points[0], element.points[1], element.points[2]}
            : std::array<Point, 4>{current, lerp(current, element.points[0], 2. / 3), lerp(element.points[1], element.points[0], 2. / 3),
                                   element.points[1]};
        const auto end = projector.map(c[3]);
        if (!end || !projector.cubic(c, mapped_current, *end, 0)) return std::nullopt;
        current = c[3];
        mapped_current = *end;
        break;
      }
      case PathVerb::close:
        if (!projector.emit(PathVerb::close, {})) return std::nullopt;
        current = start;
        mapped_current = mapped_start;
        break;
    }
  }
  out.bounds = projector.bounds();
  if (segments) *segments = projector.segments();
  return out;
}
}  // namespace vecto::core
