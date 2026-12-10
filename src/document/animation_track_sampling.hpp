#pragma once
#include "vecto/core/animation.hpp"

namespace vecto::core {
// Authored curve/tail sampling before the track's out-of-range playback rules.
[[nodiscard]] std::optional<AnimationValue> sample_track_authored(const AnimationTrack&, double,
    AnimationSamplingRules) noexcept;
[[nodiscard]] std::optional<AnimationValue> sample_track_authored(const AnimationTrack&, double) noexcept;
[[nodiscard]] std::optional<double> sample_track_authored_derivative(const AnimationTrack&, double) noexcept;
}
