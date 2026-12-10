#pragma once
#include <array>

namespace vecto::core {
// Stereo balance leaves the favored side at unity; it never folds the channels.
[[nodiscard]] std::array<double, 2> audio_stereo_balance(std::array<double, 2> input, double balance) noexcept;
} // namespace vecto::core
