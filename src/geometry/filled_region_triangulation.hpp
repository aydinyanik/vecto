#pragma once
#include "vecto/core/evaluator.hpp"
#include <stop_token>

namespace vecto::geometry {
using RegionRing = std::vector<core::Point>;
// Simple disjoint/nested contour sets use constrained ring triangulation. Returns
// false for intersections/overlaps, which use the planar region arrangement.
bool triangulate_filled_rings(const std::vector<RegionRing>& rings,
    core::FillRule rule, std::vector<RegionRing>& pieces, std::stop_token stop);
}
