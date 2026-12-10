#pragma once
#include "vecto/core/color.hpp"
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace vecto::core {
// Stroke FX outlines the alpha silhouette that reaches it, like a layer-style
// stroke: a band of Size owner-local units Outside, Inside or Centered on the
// edge, filled with a Color, a Gradient (the shared FX ramp) or a Pattern object.
// Blend Mode and Opacity are the FX's shared controls.
enum class StrokeFxPosition : unsigned char { outside, inside, center };
enum class StrokeFxFill : unsigned char { color, gradient, pattern };
// Shape Burst runs the ramp across the stroke width instead of across the artwork.
enum class StrokeFxGradientStyle : unsigned char { linear, radial, angle, reflected, diamond, shape_burst };

template <class T> inline constexpr auto stroke_fx_enum_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto stroke_fx_enum_names<StrokeFxPosition> =
    std::array<std::string_view, 3>{"outside", "inside", "center"};
template <> inline constexpr auto stroke_fx_enum_names<StrokeFxFill> =
    std::array<std::string_view, 3>{"color", "gradient", "pattern"};
template <> inline constexpr auto stroke_fx_enum_names<StrokeFxGradientStyle> =
    std::array<std::string_view, 6>{"linear", "radial", "angle", "reflected", "diamond", "shape_burst"};
template <class T> inline constexpr auto stroke_fx_enum_labels = std::array<std::string_view, 0>{};
template <> inline constexpr auto stroke_fx_enum_labels<StrokeFxPosition> =
    std::array<std::string_view, 3>{"Outside", "Inside", "Center"};
template <> inline constexpr auto stroke_fx_enum_labels<StrokeFxFill> =
    std::array<std::string_view, 3>{"Color", "Gradient", "Pattern"};
template <> inline constexpr auto stroke_fx_enum_labels<StrokeFxGradientStyle> =
    std::array<std::string_view, 6>{"Linear", "Radial", "Angle", "Reflected", "Diamond", "Shape Burst"};

template <class T> constexpr std::string_view stroke_fx_enum_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < stroke_fx_enum_names<T>.size() ? stroke_fx_enum_names<T>[index] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_stroke_fx_enum(std::string_view text) noexcept {
  for (std::size_t i = 0; i < stroke_fx_enum_names<T>.size(); ++i)
    if (stroke_fx_enum_names<T>[i] == text) return static_cast<T>(i);
  return std::nullopt;
}

struct StrokeFxSettings final {
  double size{3.0};  // Owner-local units; zero draws no stroke.
  StrokeFxPosition position{StrokeFxPosition::outside};
  StrokeFxFill fill{StrokeFxFill::color};
  Color color{255, 0, 0, 255};
  StrokeFxGradientStyle gradient_style{StrokeFxGradientStyle::linear};
  double gradient_angle{90.0};   // Degrees, turning +x toward +y.
  double gradient_scale{100.0};  // Percent of the artwork's extent.
  bool gradient_reverse{};
  double pattern_scale{100.0};   // Percent.
  double pattern_angle{};        // Degrees.
  friend bool operator==(const StrokeFxSettings&, const StrokeFxSettings&) = default;
};

struct StrokeFxPatch final {
  std::optional<double> size;
  std::optional<StrokeFxPosition> position;
  std::optional<StrokeFxFill> fill;
  std::optional<Color> color;
  std::optional<StrokeFxGradientStyle> gradient_style;
  std::optional<double> gradient_angle, gradient_scale;
  std::optional<bool> gradient_reverse;
  std::optional<double> pattern_scale, pattern_angle;
  friend bool operator==(const StrokeFxPatch&, const StrokeFxPatch&) = default;
};

struct StrokeFxParameter final {
  std::string_view property, label;
  double StrokeFxSettings::* member;
  std::optional<double> StrokeFxPatch::* patch;
  double minimum, maximum, neutral;
};
// Every numeric setting is a per-pixel Field target. Mask mode fades Size to no
// stroke, angles to zero and scales to 100%.
inline constexpr std::array<StrokeFxParameter, 5> kStrokeFxParameters{{
    {"stroke.size", "Size", &StrokeFxSettings::size, &StrokeFxPatch::size, 0, 10000, 0},
    {"stroke.gradient_angle", "Angle", &StrokeFxSettings::gradient_angle, &StrokeFxPatch::gradient_angle,
     -3600, 3600, 0},
    {"stroke.gradient_scale", "Scale", &StrokeFxSettings::gradient_scale, &StrokeFxPatch::gradient_scale,
     1, 1000, 100},
    {"stroke.pattern_scale", "Pattern Scale", &StrokeFxSettings::pattern_scale, &StrokeFxPatch::pattern_scale,
     1, 1000, 100},
    {"stroke.pattern_angle", "Pattern Angle", &StrokeFxSettings::pattern_angle, &StrokeFxPatch::pattern_angle,
     -3600, 3600, 0},
}};
// The Pattern object reference reuses the FX source slot under this address.
inline constexpr std::string_view kStrokeFxPatternProperty = "stroke.pattern";

// Whether a numeric setting affects the result for this fill (Field targets and
// inspector rows follow it).
[[nodiscard]] constexpr bool stroke_fx_parameter_applies(const StrokeFxSettings& value,
                                                         std::string_view property) noexcept {
  if (property.starts_with("stroke.gradient_")) return value.fill == StrokeFxFill::gradient;
  if (property.starts_with("stroke.pattern_")) return value.fill == StrokeFxFill::pattern;
  return true;
}
void apply_stroke_fx_patch(StrokeFxSettings&, const StrokeFxPatch&);
[[nodiscard]] bool valid_stroke_fx(const StrokeFxSettings&) noexcept;
} // namespace vecto::core
