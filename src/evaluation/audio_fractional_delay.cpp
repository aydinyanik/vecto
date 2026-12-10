#include "audio_fractional_delay.hpp"

namespace vecto::core {
double AudioFractionalDelay::read(double delay, unsigned channel) const noexcept {
  const auto integral = static_cast<std::size_t>(delay);
  const auto t = delay - double(integral);
  const auto at = [&](std::size_t ago) { return line[(write + line.size() - ago) % line.size()][channel]; };
  const auto y0 = at(integral), y1 = at(integral + 1), d = y1 - y0;
  const auto slope = [](double a, double b) {
    return (a > 0. && b > 0.) || (a < 0. && b < 0.) ? 2. * a * b / (a + b) : 0.;
  };
  // Chorus's monotone cubic Hermite with harmonic-mean tangents, unchanged
  // for delays >= 1. The newest endpoint has a causal one-sided tangent;
  // this permits Vibrato to collapse continuously to an exact zero-delay read.
  const auto m0 = integral == 0 ? d : slope(y0 - at(integral - 1), d);
  const auto m1 = slope(d, at(integral + 2) - y1);
  return y0 + t * (m0 + t * (3. * d - 2. * m0 - m1 + t * (m0 + m1 - 2. * d)));
}
}
