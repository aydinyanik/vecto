#pragma once
// Radius-independent selection refinements: exact Euclidean distance
// transforms and separable box blurs, split across the shared work pool.
#include "vecto/core/pixel_selection.hpp"

#include <cstdint>
#include <stop_token>
#include <vector>

namespace vecto::core::detail {

// Squared Euclidean distance, in pixels, from every pixel of a width x height
// grid to the nearest pixel whose `feature` byte is nonzero (Felzenszwalb and
// Huttenlocher's separable lower envelope). Grids without any feature hold a
// huge value everywhere.
[[nodiscard]] std::vector<float> squared_feature_distance(const std::vector<std::uint8_t>& feature, int width, int height,
                                                          std::stop_token stop);

// `passes` horizontal and vertical box blurs of radius `radius` in place;
// pixels outside the grid count as zero.
void box_blur(std::vector<float>& values, int width, int height, int radius, int passes, std::stop_token stop);

// Grow, Shrink, Smooth, Border and Feather (PixelSelectionRefine), round and
// antialiased at the 50% outline. `domain` bounds Shrink: pixels outside it are
// not unselected, so a selection touching the canvas edge stays there.
[[nodiscard]] PixelMask refine_by_distance(const PixelMask& mask, PixelSelectionRefine kind, int radius, PixelRect domain,
                                           std::stop_token stop);

}  // namespace vecto::core::detail
