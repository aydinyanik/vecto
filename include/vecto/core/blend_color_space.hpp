#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

enum class BlendColorSpace : std::uint8_t { oklch, oklab, lab, lch, srgb, linear_srgb };
inline constexpr std::array<std::string_view, 6> kBlendColorSpaceNames{
    "oklch", "oklab", "lab", "lch", "srgb", "linear-srgb"};
inline constexpr std::array<std::string_view, 6> kBlendColorSpaceLabels{
    "OKLCH", "OKLab", "CIELAB (D50)", "CIELCH (D50)", "sRGB", "Linear sRGB"};

[[nodiscard]] constexpr std::string_view blend_color_space_name(BlendColorSpace mode) noexcept {
  const auto index = static_cast<std::size_t>(mode);
  return index < kBlendColorSpaceNames.size() ? kBlendColorSpaceNames[index] : std::string_view{};
}
[[nodiscard]] constexpr std::optional<BlendColorSpace> parse_blend_color_space(
    std::string_view name) noexcept {
  for (std::size_t index = 0; index < kBlendColorSpaceNames.size(); ++index)
    if (name == kBlendColorSpaceNames[index]) return static_cast<BlendColorSpace>(index);
  return std::nullopt;
}

}  // namespace vecto::core
