#include "vecto/geometry/contour_fit.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <algorithm>

namespace vecto::geometry {
using core::PathVerb;

core::CanonicalPath fit_closed_contours(const core::CanonicalPath& polygons, double tolerance) {
  core::CanonicalPath result;
  std::vector<PencilSample> samples;
  const auto flush = [&] {
    if (samples.size() < 3) return;
    const auto fit = fit_pencil_cleanup_with_error(samples, tolerance, true);
    if (!fit) {
      result.elements.push_back({PathVerb::move, {samples.front().position}});
      for (std::size_t i = 1; i < samples.size(); ++i) result.elements.push_back({PathVerb::line, {samples[i].position}});
    } else {
      result.elements.push_back({PathVerb::move, {fit.cubics.front().start}});
      for (const auto& cubic : fit.cubics)
        result.elements.push_back({PathVerb::cubic, {cubic.control1, cubic.control2, cubic.end}});
    }
    result.elements.push_back({PathVerb::close, {}});
  };
  for (const auto& element : polygons.elements) {
    if (element.verb == PathVerb::move) {
      flush();
      samples.clear();
    }
    if (element.verb == PathVerb::close) continue;
    const auto& point = element.points[element.verb == PathVerb::cubic ? 2 : element.verb == PathVerb::quadratic ? 1 : 0];
    samples.push_back({point});
  }
  flush();
  // The control points bound the curves; overlap tests and culling read these bounds.
  double left{}, top{}, right{}, bottom{};
  bool first = true;
  for (const auto& element : result.elements)
    for (std::size_t index = 0; index < (element.verb == PathVerb::cubic ? 3U : element.verb == PathVerb::close ? 0U : 1U); ++index) {
      const auto& point = element.points[index];
      left = first ? point.x : std::min(left, point.x);
      right = first ? point.x : std::max(right, point.x);
      top = first ? point.y : std::min(top, point.y);
      bottom = first ? point.y : std::max(bottom, point.y);
      first = false;
    }
  result.bounds = {left, top, right - left, bottom - top};
  return result;
}
}  // namespace vecto::geometry
