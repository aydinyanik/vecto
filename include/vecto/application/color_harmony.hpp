#pragma once

#include "vecto/core/color_animation.hpp"

#include <array>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::application {

// Hue geometry of the Color panel picker. `oklch` is the perceptual picker (OKHSV
// field, OKLCH hue) and rotates hue at constant lightness/chroma; HSV rotates device
// hue; RYB rotates the painter's wheel (red-green, blue-orange and yellow-violet
// complements) over HSV hue.
enum class ColorWheelKind : std::uint8_t { oklch, hsv, ryb };
inline constexpr std::array kColorWheelKinds{ColorWheelKind::oklch, ColorWheelKind::hsv,
                                             ColorWheelKind::ryb};
[[nodiscard]] std::string_view color_wheel_name(ColorWheelKind wheel) noexcept;

enum class HarmonyRule : std::uint8_t {
  complementary, split_complementary, analogous, triadic, square, rectangle,
  monochromatic, shades, custom
};
// Palette styling is a transient suggestion preference, not an authored color property.
enum class HarmonyStyle : std::uint8_t { faithful, vibrant };
inline constexpr std::array kHarmonyRules{
    HarmonyRule::complementary, HarmonyRule::split_complementary, HarmonyRule::analogous,
    HarmonyRule::triadic, HarmonyRule::square, HarmonyRule::rectangle,
    HarmonyRule::monochromatic, HarmonyRule::shades, HarmonyRule::custom};
[[nodiscard]] std::string_view harmony_rule_name(HarmonyRule rule) noexcept;
// Rules whose secondary hues move symmetrically with a spread angle.
[[nodiscard]] bool harmony_rule_has_spread(HarmonyRule rule) noexcept;

// One harmony member relative to the base color: a hue rotation on the selected
// wheel plus an OKLCH lightness offset (monochromatic/shade rules).
struct HarmonyMember final {
  double hue_offset{};
  double lightness_offset{};
  friend bool operator==(const HarmonyMember&, const HarmonyMember&) = default;
};

// Members for a rule; the base is always member 0. `spread` (degrees) applies to
// analogous, split-complementary and rectangle rules. Custom rules use `custom`.
[[nodiscard]] std::vector<HarmonyMember> harmony_members(
    HarmonyRule rule, double spread, const std::vector<HarmonyMember>& custom = {});

// Wheel angle (degrees, 0 = red) of a color on the given wheel.
[[nodiscard]] double color_wheel_hue(core::Color color, ColorWheelKind wheel) noexcept;
// Rotate `color` on the wheel by `degrees` while keeping its other coordinates.
[[nodiscard]] core::Color rotate_color_hue(core::Color color, double degrees,
                                           ColorWheelKind wheel) noexcept;
// RYB painter's wheel <-> HSV hue remapping (piecewise linear, monotonic).
[[nodiscard]] double ryb_hue_from_hsv_hue(double hue) noexcept;
[[nodiscard]] double hsv_hue_from_ryb_hue(double hue) noexcept;

// Harmony colors in member order, gamut-mapped into `gamut` by OKLCH chroma
// reduction so every suggestion is reproducible on the document profile. Results
// are tagged with the profile's RGB encoding and keep the base alpha. The base is
// unchanged. Vibrant balances chromatic accents, deeper tones and lighter tints;
// faithful keeps the source's lightness/chroma apart from the rule's tone offsets.
[[nodiscard]] std::vector<core::Color> harmony_colors(
    core::Color base, const std::vector<HarmonyMember>& members, ColorWheelKind wheel,
    core::ColorProfile gamut, HarmonyStyle style = HarmonyStyle::vibrant);

// CPANEL-001 perceptual picker: an OKHSV-style square over OKLCH hue. Saturation 0..1
// runs from white/grey to the hue's most chromatic color (its cusp in `gamut`) and
// value 0..1 from black to that top edge, so every point is a displayable color.
struct HueCusp final { double lightness{}, chroma{}; };
[[nodiscard]] HueCusp gamut_cusp(double hue, core::ColorProfile gamut) noexcept;
[[nodiscard]] core::Color okhsv_color(double hue, double saturation, double value, double alpha,
                                      core::ColorProfile gamut) noexcept;
// Inverse of okhsv_color: {saturation, value} of a color's OKLCH hue (clamped).
[[nodiscard]] std::array<double, 2> okhsv_coordinates(core::Color color, core::ColorProfile gamut) noexcept;

// Keeps OKLCH lightness and hue and lowers chroma until the color fits `gamut`
// (CSS Color 4 style). In-gamut colors are returned converted, unchanged in value.
[[nodiscard]] core::Color gamut_map_oklch(core::Color color, core::ColorProfile gamut) noexcept;

}  // namespace vecto::application
