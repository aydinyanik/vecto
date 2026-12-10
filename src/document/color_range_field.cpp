#include "vecto/core/color_range_field.hpp"
#include "vecto/core/hsv_curves.hpp"
#include <algorithm>
#include <cmath>
namespace vecto::core {
std::string_view color_range_companion_property(std::string_view property) noexcept {
  if (property == "field.color_range.saturation_min") return "field.color_range.saturation_max";
  if (property == "field.color_range.saturation_max") return "field.color_range.saturation_min";
  if (property == "field.color_range.brightness_min") return "field.color_range.brightness_max";
  if (property == "field.color_range.brightness_max") return "field.color_range.brightness_min";
  return {};
}
bool valid_color_range_field(const ColorRangeFieldSettings& value) noexcept {
#define COLOR_RANGE_NUMBER(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE) \
  if (!std::isfinite(value.MEMBER) || value.MEMBER < LOW || value.MEMBER > HIGH) return false;
#define COLOR_RANGE_BOOL(MEMBER, DEFAULT, LABEL)
#include "vecto/core/color_range_field_properties.inc"
#undef COLOR_RANGE_NUMBER
#undef COLOR_RANGE_BOOL
  return true;
}
double sample_color_range_field(const ColorRangeFieldSettings& s, std::array<double, 3> linear, double alpha) noexcept {
  if (alpha <= 0 || s.saturation_min > s.saturation_max || s.brightness_min > s.brightness_max) return 0;
  const auto smooth = [](double value) { const double t = std::clamp(value, 0.0, 1.0); return t*t*(3-2*t); };
  const auto band = [&](double x, double low, double high, double feather) {
    if (low > high) return 0.0;
    const double outside = std::max(low - x, x - high);
    return outside <= 0 ? 1.0 : feather > 0 ? 1 - smooth(outside / feather) : 0.0;
  };
  double brightness_weight = 1;
  if (s.use_luminance) {
    brightness_weight = band(.2126 * linear[0] + .7152 * linear[1] + .0722 * linear[2],
        s.brightness_min, s.brightness_max, s.brightness_softness);
    if (brightness_weight == 0) return 0;
  }
  const double coverage = s.coverage_weighted ? std::clamp(alpha, 0.0, 1.0) : 1.0;
  const auto encode = [](double value) {
    const double magnitude = std::abs(value);
    return std::copysign(magnitude <= .0031308 ? 12.92 * magnitude : 1.055 * std::pow(magnitude, 1.0 / 2.4) - .055, value);
  };
  // Nonnegative RGB (including HDR) has HSV saturation in [0, 1]. A full
  // qualifier needs no RGB conversion; Value-only selection needs just max RGB.
  if (s.hue_width >= 360 && s.saturation_min <= 0 && s.saturation_max >= 1 &&
      linear[0] >= 0 && linear[1] >= 0 && linear[2] >= 0) {
    if (!s.use_luminance) brightness_weight = band(encode(std::max({linear[0], linear[1], linear[2]})),
        s.brightness_min, s.brightness_max, s.brightness_softness);
    return brightness_weight * coverage;
  }
  auto encoded = linear;
  for (auto& value : encoded) {
    value = encode(value);
  }
  const auto hsv = rgb_hsv(encoded);
  const double distance = std::abs(std::remainder(hsv[0] * 360 - s.hue_center, 360.0));
  const double hue = s.hue_width >= 360 ? 1 : band(distance, 0, s.hue_width / 2, s.hue_softness);
  if (!s.use_luminance) brightness_weight = band(hsv[2], s.brightness_min, s.brightness_max, s.brightness_softness);
  return hue * band(hsv[1], s.saturation_min, s.saturation_max, s.saturation_softness) *
      brightness_weight * coverage;
}
} // namespace vecto::core
