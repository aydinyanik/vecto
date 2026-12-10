#pragma once
#include "vecto/core/animation.hpp"
#include <optional>
#include <span>

namespace vecto::core {
class Document;
class SessionCommands;
struct PropertyEdit;

[[nodiscard]] std::optional<AnimationValue> edited_procedural_animation_value(
    const AnimationValue& current, const PropertyEdit& edit);
[[nodiscard]] std::optional<AnimationValue> edited_procedural_animation_value(
    const AnimationValue& current, const PropertyEdit& edit, const Document& candidate,
    const SessionCommands& session, Uuid owner, std::span<const AnimationSample> pending);
} // namespace vecto::core
