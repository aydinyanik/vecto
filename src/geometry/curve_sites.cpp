#include "curve_sites.hpp"

#include "point_math.hpp"

#include <algorithm>

namespace vecto::geometry {

std::vector<CurveSite> polyline_sites(const std::vector<core::Point>& points,
    const std::vector<bool>& anchors, const std::vector<std::size_t>& elements, bool closed) {
  std::vector<CurveSite> sites(points.size());
  if (points.empty() || anchors.size() != points.size() || elements.size() != points.size()) return sites;
  std::size_t previous = elements.front();
  std::vector<double> lengths;
  for (std::size_t index = 0; index < points.size();) {
    if (anchors[index]) {
      sites[index] = {previous, elements[index], 1.0};
      previous = elements[index++];
      continue;
    }
    // A run of points inside one segment, up to the anchor that ends it.
    std::size_t end = index;
    while (end < points.size() && !anchors[end]) ++end;
    lengths.clear();
    double total{};
    core::Point last = points[index ? index - 1 : index];
    for (auto at = index; at < end; ++at) {
      total += point_math::length(point_math::sub(points[at], last));
      lengths.push_back(total);
      last = points[at];
    }
    if (end < points.size() || closed)
      total += point_math::length(point_math::sub(end < points.size() ? points[end] : points.front(), last));
    for (auto at = index; at < end; ++at)
      sites[at] = {previous, elements[at], total > 0.0 ? lengths[at - index] / total : 1.0};
    index = end;
  }
  return sites;
}

CurveSite site_on_edge(const std::vector<core::Point>& points, const std::vector<CurveSite>& sites,
                       std::size_t a, core::Point point) {
  const std::size_t b = (a + 1) % points.size();
  const core::Point edge = point_math::sub(points[b], points[a]);
  const double squared = point_math::dot(edge, edge);
  return edge_site(sites[a], sites[b], squared > 1e-18
      ? std::clamp(point_math::dot(point_math::sub(point, points[a]), edge) / squared, 0.0, 1.0) : 0.0);
}

}  // namespace vecto::geometry
