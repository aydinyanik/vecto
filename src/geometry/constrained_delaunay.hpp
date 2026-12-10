#pragma once
#include "filled_region_triangulation.hpp"
namespace vecto::geometry {
// Fill-preserving triangulation; interior edge flips never remove a boundary.
bool constrained_delaunay(const std::vector<RegionRing>& contours, core::FillRule rule,
    const std::vector<core::Point>& interior, std::vector<RegionRing>& triangles,
    std::stop_token stop = {});
}
