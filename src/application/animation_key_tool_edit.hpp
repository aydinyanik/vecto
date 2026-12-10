#pragma once

#include "vecto/core/animation_key_tools.hpp"

namespace vecto::core {
// Both documents belong to the same key transaction; publish only on success.
ActionResult apply_animation_key_tool(Document& candidate, const Document& baseline,
    std::span<const TrackKeyRef>, AnimationKeyTool, const AnimationKeyToolOptions&,
    std::vector<TrackKeyRef>& retained);
} // namespace vecto::core
