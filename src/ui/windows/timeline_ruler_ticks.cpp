#include "timeline_ruler_ticks.hpp"

namespace vecto::ui::windows {

int timeline_frame_interval(double fps) {
  const int rate = static_cast<int>(std::clamp(std::ceil(std::isfinite(fps) ? fps : 24), 1.0, 100000.0));
  int best = 1;
  for (int divisor = 1; divisor <= std::min(rate, 9); ++divisor)
    if (rate % divisor == 0 && std::abs(divisor - 5) <= std::abs(best - 5)) best = divisor;
  return best;
}

double timeline_grid_step(double fps, double span, double pixels, double minimum_pixels, bool subframes) {
  const double desired = minimum_pixels * span / std::max(1.0, pixels);
  if (subframes && desired > 0 && desired < 1) {
    const double power = std::pow(10.0, std::floor(std::log10(desired)));
    const double unit = desired / power;
    return std::max(1e-6, power * (unit <= 1 ? 1 : unit <= 2 ? 2 : unit <= 5 ? 5 : 10));
  }
  const double base = timeline_frame_interval(fps);
  return base * std::max(1.0, std::ceil(minimum_pixels * span / (std::max(1.0, pixels) * base)));
}

}  // namespace vecto::ui::windows
