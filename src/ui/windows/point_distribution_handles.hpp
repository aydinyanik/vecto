#pragma once
#include "parameter_handle_symbols.hpp"
#include <numbers>

namespace vecto::ui::windows {
struct PointDistributionHandles final {
  std::array<core::Point,5> local{};
  std::size_t count{};
};
// Shared by Cloner and Point Generator; manual point clouds have no size intent.
PointDistributionHandles point_distribution_handles(const core::PointGenerationIntent& value);
std::array<core::Point,5> point_distribution_world_handles(
    const core::PointGenerationIntent& value, const core::AffineTransform& world, double view_scale);
} // namespace vecto::ui::windows
