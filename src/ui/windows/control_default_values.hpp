#pragma once
#include "vecto/core/profile_animation.hpp"
#include <utility>
#include <vector>

namespace vecto::ui::windows {
// Defaults describe values; the current control owns its point identities.
// Used for whole-profile submission, not for refresh or evaluated geometry.
template <typename Point>
std::vector<Point> default_points_with_ids(std::vector<Point> value,
                                         const std::vector<Point>& current) {
  return core::profile_replacement_with_ids(std::move(value), current);
}
std::vector<core::SplineProfilePoint> linear_profile_default(double low, double high);
} // namespace vecto::ui::windows
