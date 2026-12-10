#include "audio_stereo_balance.hpp"
#include <cmath>
#include <numbers>

namespace vecto::core {
std::array<double, 2> audio_stereo_balance(std::array<double, 2> input, double balance) noexcept {
  if (balance != 0.) input[balance > 0. ? 0 : 1] *= std::abs(balance) == 1. ? 0. :
      std::cos(std::abs(balance) * std::numbers::pi / 2.);
  return input;
}
} // namespace vecto::core
