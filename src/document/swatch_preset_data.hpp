#pragma once

// Internal preset tables for swatch_presets.cpp. An entry value is "#RRGGBB"
// or "#RRGGBBAA" (sRGB), "c/m/y/k" (CMYK percentages), or several such values separated by
// spaces for a gradient with evenly spaced stops. An empty name uses the hex.

#include <span>
#include <string_view>

namespace vecto::core::detail {

struct PresetEntry final {
  std::string_view name;
  std::string_view value;
};

struct SwatchPresetTable final {
  std::string_view name;
  std::string_view category;
  bool spot{};
  std::span<const PresetEntry> entries;
};

[[nodiscard]] std::span<const SwatchPresetTable> game_swatch_presets() noexcept;
[[nodiscard]] std::span<const SwatchPresetTable> theme_swatch_presets() noexcept;
[[nodiscard]] std::span<const SwatchPresetTable> print_swatch_presets() noexcept;
[[nodiscard]] std::span<const SwatchPresetTable> transparent_swatch_presets() noexcept;
[[nodiscard]] std::span<const SwatchPresetTable> gradient_swatch_presets() noexcept;

}  // namespace vecto::core::detail
