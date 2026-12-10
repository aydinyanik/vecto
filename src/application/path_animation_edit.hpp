#pragma once

#include "vecto/core/document.hpp"

namespace vecto::core {

// Stage contour edits against their displayed pose, preserving authored companions
// and routing changed point channels through the ordinary animation policy.
bool replace_animated_path(Document& document, const Document& displayed,
    PathIntent edited, bool auto_key, std::int32_t frame,
    std::int32_t playback_start, AnimationInterpolation interpolation);

}  // namespace vecto::core
