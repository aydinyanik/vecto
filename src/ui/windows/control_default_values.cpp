#include "control_default_values.hpp"

namespace vecto::ui::windows {

std::vector<core::SplineProfilePoint> linear_profile_default(double low, double high) {
  const double tangent = (high - low) / 3.0;
  return {{{}, 0.0, low, {}, {1.0 / 3.0, tangent}},
          {{}, 1.0, high, {-1.0 / 3.0, -tangent}, {}}};
}

}  // namespace vecto::ui::windows
