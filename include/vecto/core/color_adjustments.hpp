#pragma once
#include "vecto/core/color.hpp"
#include <optional>

namespace vecto::core {
// Selection distance and feather width are in OKLab units. Swatch alpha is kept
// as authored picker state; replacement changes RGB only, never input coverage.
struct ColorReplaceSettings final {
  Color source_color{255,0,0,255}, target_color{0,128,255,255};
  double tolerance{.15}, softness{.1};
  bool preserve_shading{true};
  friend bool operator==(const ColorReplaceSettings&,const ColorReplaceSettings&) = default;
};
struct ColorReplacePatch final {
  std::optional<Color> source_color{}, target_color{};
  std::optional<double> tolerance{}, softness{};
  std::optional<bool> preserve_shading{};
  friend bool operator==(const ColorReplacePatch&,const ColorReplacePatch&) = default;
};
// Relative chromatic balance, displayed as -100..100. Zero is an exact identity;
// positive temperature warms, positive tint shifts green toward magenta.
struct TemperatureTintSettings final {
  double temperature{}, tint{};
  friend bool operator==(const TemperatureTintSettings&,const TemperatureTintSettings&) = default;
};
struct TemperatureTintPatch final {
  std::optional<double> temperature{}, tint{};
  friend bool operator==(const TemperatureTintPatch&,const TemperatureTintPatch&) = default;
};
void apply_color_replace_patch(ColorReplaceSettings&,const ColorReplacePatch&);
void apply_temperature_tint_patch(TemperatureTintSettings&,const TemperatureTintPatch&);
[[nodiscard]] bool valid_color_replace(const ColorReplaceSettings&) noexcept;
[[nodiscard]] bool valid_temperature_tint(const TemperatureTintSettings&) noexcept;
} // namespace vecto::core
