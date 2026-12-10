#pragma once
#include "vecto/core/pixel_selection.hpp"

namespace vecto::core {
std::shared_ptr<const PixelSelectionContours> build_pixel_selection_contours(
    PixelRect bounds, std::span<const std::uint8_t> coverage, std::stop_token stop);
}
