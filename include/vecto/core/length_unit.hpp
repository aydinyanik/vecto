#pragma once
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>

namespace vecto::core {
// Logical document pixels are independent of display DPI and output resolution.
enum class LengthUnit : std::uint8_t { pixels, millimeters, centimeters, inches };
inline constexpr double document_pixels_per_inch = 96.0;
[[nodiscard]] constexpr double pixels_per_unit(LengthUnit unit) noexcept {
  switch (unit) {
    case LengthUnit::pixels: return 1.0;
    case LengthUnit::millimeters: return document_pixels_per_inch / 25.4;
    case LengthUnit::centimeters: return document_pixels_per_inch / 2.54;
    case LengthUnit::inches: return document_pixels_per_inch;
  }
  return 1.0;
}
[[nodiscard]] constexpr double length_to_pixels(double value, LengthUnit unit) noexcept {
  return value * pixels_per_unit(unit);
}
[[nodiscard]] constexpr double length_from_pixels(double value, LengthUnit unit) noexcept {
  return value / pixels_per_unit(unit);
}
[[nodiscard]] constexpr std::string_view length_unit_symbol(LengthUnit unit) noexcept {
  switch (unit) {
    case LengthUnit::pixels: return "px";
    case LengthUnit::millimeters: return "mm";
    case LengthUnit::centimeters: return "cm";
    case LengthUnit::inches: return "in";
  }
  return {};
}
[[nodiscard]] constexpr std::optional<LengthUnit> parse_length_unit(std::string_view unit) noexcept {
  for (auto value : {LengthUnit::pixels, LengthUnit::millimeters, LengthUnit::centimeters, LengthUnit::inches})
    if (length_unit_symbol(value) == unit) return value;
  return std::nullopt;
}
} // namespace vecto::core
