#pragma once
#include "vecto/core/canonical_path.hpp"
#include <memory>
#include <vector>

namespace vecto::core::curvature {
struct VisibilitySegment final { Point a, b, normal_a, normal_b; };
// Closed fill coverage only, resolved by the application's geometry adapter.
[[nodiscard]] std::vector<VisibilitySegment> region_segments(
    const std::vector<std::shared_ptr<const CanonicalPath>>& paths,
    const std::vector<std::shared_ptr<const CanonicalPath>>& subtract = {});
}  // namespace vecto::core::curvature
