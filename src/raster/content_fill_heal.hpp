#pragma once
#include "vecto/core/content_aware_fill.hpp"

#include <stop_token>

namespace vecto::core {

// Content-Aware Fill on the Spot Healing solver (paint_heal.hpp), for every fill that
// needs no rotation. Same contract as content_aware_fill().
[[nodiscard]] ContentFillImage content_fill_by_healing(const ContentFillImage& source, const PixelMask& hole,
                                                       const ContentFillOptions& options, std::stop_token stop);

}  // namespace vecto::core
