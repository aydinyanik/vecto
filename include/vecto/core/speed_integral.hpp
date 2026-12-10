#pragma once
#include "vecto/core/animation.hpp"

namespace vecto::core {
// Signed integral of a keyed numeric rate over [from_frame, to_frame], in
// value*frames. Sampled values are clamped to [low, high]; segments split at keys
// so tangent discontinuities never defeat the adaptive Simpson refinement. NaN
// reports an exhausted bounded work budget.
[[nodiscard]] double speed_track_integral(const AnimationTrack& track, double from_frame, double to_frame,
    double base, double low, double high) noexcept;
} // namespace vecto::core
