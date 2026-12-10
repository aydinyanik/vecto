#pragma once
#include "vecto/core/action_result.hpp"
#include "vecto/core/animation.hpp"
namespace vecto::application {
// Stages one compound color through the shared component/active-track routing.
// Caller owns validation of topology, atomic publication, evaluation and history.
[[nodiscard]] core::ActionResult stage_authored_color_edit(core::Document&, const core::AnimationPropertyAddress&,
    core::Color current, core::Color next, bool auto_key, double frame, core::AnimationInterpolation);
}
