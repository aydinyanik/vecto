#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>

namespace vecto::core {

// Editor navigation state, distinct from playback bounds and key selection.
struct MotionPathRange final {
  double first{}, last{};
  friend bool operator==(const MotionPathRange&, const MotionPathRange&) = default;
};

// Times must be sorted and distinct. Exact keys do not consume either side's
// quota. Outside the keyed span, retain the nearest available pair.
[[nodiscard]] inline std::optional<MotionPathRange> motion_path_auto_range(
    std::span<const double> times, double frame, double effective_tail_end) noexcept {
  if (times.empty() || !std::isfinite(frame)) return std::nullopt;
  const auto before = std::lower_bound(times.begin(), times.end(), frame);
  const auto after = std::upper_bound(times.begin(), times.end(), frame);
  const auto left = static_cast<std::size_t>(before - times.begin());
  const auto right = static_cast<std::size_t>(after - times.begin());
  const auto first = left > 1 ? left - 2 : 0;
  const auto last = std::min(times.size() - 1, right + 1);
  MotionPathRange range{times[first], times[last]};
  if (last + 1 == times.size() && std::isfinite(effective_tail_end))
    range.last = std::max(range.last, effective_tail_end);
  return range;
}

// Cadence is rounded ONCE and aligned to zero, including for negative frames.
// Fractional broadcast rates use nominal frame cadence, never alternating gaps.
[[nodiscard]] inline double motion_path_dot_cadence(
    MotionPathRange range, double fps, std::size_t budget = 100) noexcept {
  if (!std::isfinite(range.first) || !std::isfinite(range.last) ||
      range.last < range.first || !std::isfinite(fps) || fps <= 0) return 1;
  budget = std::max<std::size_t>(1, budget);
  const auto fits = [&](double stride) {
    return std::max(0.0, std::floor(range.last / stride) -
        std::ceil(range.first / stride) + 1.0) <= static_cast<double>(budget);
  };
  if (fits(1)) return 1;
  const double nominal = std::max(1.0, std::round(fps));
  double previous = 1;
  for (const double seconds : {0.25, 0.5, 1.0, 2.0, 5.0}) {
    const double stride = std::max(1.0, std::round(nominal * seconds));
    if (stride > previous && fits(stride)) return stride;
    previous = std::max(previous, stride);
  }
  for (double decade = 10; std::isfinite(decade); decade *= 10) {
    for (const double multiplier : {1.0, 2.0, 5.0}) {
      const double stride = std::max(1.0, std::round(nominal * decade * multiplier));
      if (stride > previous && fits(stride)) return stride;
      previous = std::max(previous, stride);
    }
  }
  return std::max(1.0, range.last - range.first + 1.0);
}

}  // namespace vecto::core
