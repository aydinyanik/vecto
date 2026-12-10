#pragma once

#include "vecto/geometry/generate.hpp"

#include <cmath>
#include <cstddef>
#include <vector>

namespace vecto::geometry {

// The CurveSite of each point of a flattened contour. `anchors` marks the points
// that end a source element; `elements` names the element each point lies on.
// Points between two anchors take their arc-length fraction along the segment.
[[nodiscard]] std::vector<CurveSite> polyline_sites(const std::vector<core::Point>& points,
    const std::vector<bool>& anchors, const std::vector<std::size_t>& elements, bool closed);

// The site `u` along the edge from a point at `a` to the next point at `b`.
[[nodiscard]] inline CurveSite edge_site(CurveSite a, CurveSite b, double u) noexcept {
  return a.t >= 1.0 ? CurveSite{a.to, b.to, u * b.t} : CurveSite{a.from, a.to, std::lerp(a.t, b.t, u)};
}

// The site of `point` on the edge from flattened point `a` to the next one.
[[nodiscard]] CurveSite site_on_edge(const std::vector<core::Point>& points, const std::vector<CurveSite>& sites,
                                     std::size_t a, core::Point point);

}  // namespace vecto::geometry
