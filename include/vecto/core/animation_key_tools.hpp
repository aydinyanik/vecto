#pragma once

#include "vecto/core/action_result.hpp"
#include "vecto/core/animation.hpp"
#include <span>

namespace vecto::core {
enum class AnimationKeyTool { amplify, ease, smooth, simplify, match_loop, clamp_overshoot };
enum class AnimationKeyBaseline { endpoint_line, mean, zero, custom };
enum class AnimationEaseSide { both, incoming, outgoing };

// Transient command settings, not authored animation properties.
struct AnimationKeyToolOptions final {
  double amount{1.0}; // Gain, ease reach, smoothing strength, or absolute simplify tolerance.
  AnimationKeyBaseline baseline{AnimationKeyBaseline::endpoint_line};
  double baseline_value{};
  AnimationEaseSide side{AnimationEaseSide::both};
};

[[nodiscard]] ActionResult animation_key_tool_available(const Document&,
    std::span<const TrackKeyRef>, AnimationKeyTool);
} // namespace vecto::core
