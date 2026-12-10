#pragma once

#include "vecto/core/color.hpp"

#include <cstdint>
#include <vector>

namespace vecto::application {

// CPANEL-005 Recolor: maps artwork colors onto harmony colors. Chromatic sources
// are ordered by OKLCH hue and distributed across the harmony members in order;
// each group takes its member's hue and keeps the sources' lightness and chroma
// relationships around the member. Near-neutral sources (and fully transparent
// ones) are unchanged. Results are gamut-mapped into `gamut`, keeping alpha.
[[nodiscard]] std::vector<core::Color> recolor_to_harmony(const std::vector<core::Color>& sources,
                                                          const std::vector<core::Color>& harmony,
                                                          core::ColorProfile gamut);

// CPANEL-006: `count` dominant colors of straight-alpha sRGB pixels by k-means++
// in OKLab (coverage weighted, deterministic for a seed), most dominant first.
[[nodiscard]] std::vector<core::Color> extract_palette(const std::vector<core::Color>& pixels,
                                                       std::size_t count, std::uint64_t seed = 1);

}  // namespace vecto::application
