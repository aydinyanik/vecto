#pragma once

#include "vecto/core/animation_key_tools.hpp"
#include <cstddef>

namespace vecto::core {
// Source is immutable. Working keys have explicit tangents, so removing an interior
// key cannot change automatic tangents outside the selected run.
ActionResult simplify_animation_keys(const AnimationTrack& source, AnimationTrack& working,
    std::span<const Uuid> selected, double tolerance, std::size_t& budget);
} // namespace vecto::core
