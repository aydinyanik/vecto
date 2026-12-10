#pragma once

#include "vecto/core/color.hpp"
#include <span>
#include <vector>

namespace vecto::application {
struct AssetPaletteColor final {
  core::Color color;  // Straight, encoded sRGB, independent of preview backgrounds.
  core::Color lab;    // CIE Lab D50, cached for perceptual comparison.
  double weight{};
};
struct AssetPalette final {
  std::vector<AssetPaletteColor> colors;  // Most prevalent first, at most eight.
  bool recolorable{};  // Requires source semantics, never grayscale pixels alone.
};
struct AssetColorFilter final {
  std::vector<core::Color> colors;
  double tolerance{18};  // Delta E 76 in CIE Lab D50.
  bool dominant{}, all{}, include_recolorable{true};
};
// Tightly packed, straight RGBA8 in sRGB. Alpha weights coverage; zero alpha is ignored.
[[nodiscard]] AssetPalette extract_asset_palette(std::span<const std::uint8_t> rgba);
[[nodiscard]] bool asset_palette_matches(const AssetColorFilter&, const AssetPalette*);
}  // namespace vecto::application
