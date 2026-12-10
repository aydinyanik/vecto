#include "vecto/core/temporal_track_sample.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

TemporalOffset temporal_offset(double centre, double middle, double tap) noexcept {
  TemporalOffset result;
  if (!std::isfinite(centre) || !std::isfinite(middle) || !std::isfinite(tap)) {
    result.hold = true;
    return result;
  }
  const double delta = tap - centre, half = middle - centre;
  // Beyond the reach, or a midpoint that is not about halfway (a step, wrap or reversal of the
  // clip's mapping), the tap holds; within half a frame a smooth mapping always passes.
  if (std::abs(delta) > kTemporalReach || std::abs(delta - 2 * half) > std::max(0.5, 0.5 * std::abs(delta))) {
    result.hold = true;
    return result;
  }
  result.delta = delta;
  return result;
}

}  // namespace vecto::core
