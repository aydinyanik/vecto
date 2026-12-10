#pragma once
#include <array>
#include <string_view>
namespace vecto::core {
struct ColorRangeFieldSettings final {
#define COLOR_RANGE_NUMBER(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE) double MEMBER{DEFAULT};
#define COLOR_RANGE_BOOL(MEMBER, DEFAULT, LABEL) bool MEMBER{DEFAULT};
#include "color_range_field_properties.inc"
#undef COLOR_RANGE_NUMBER
#undef COLOR_RANGE_BOOL
  friend bool operator==(const ColorRangeFieldSettings&, const ColorRangeFieldSettings&) = default;
};
[[nodiscard]] bool valid_color_range_field(const ColorRangeFieldSettings&) noexcept;
// Empty for properties other than a Saturation/Brightness interval endpoint.
[[nodiscard]] std::string_view color_range_companion_property(std::string_view) noexcept;
// Incoming straight linear-sRGB; HSV selection uses extended encoded sRGB.
// Crossed bounds define an empty interval, including during sampled animation.
[[nodiscard]] double sample_color_range_field(const ColorRangeFieldSettings&,
                                              std::array<double, 3> linear_rgb, double alpha) noexcept;
} // namespace vecto::core
