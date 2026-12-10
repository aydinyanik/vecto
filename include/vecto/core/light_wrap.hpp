#pragma once

#include "vecto/core/color.hpp"
#include "vecto/core/noise.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
// Light Wrap spills the light around a layer onto its inside edges. Width and
// Softness are owner-local units; Angle uses the Bevel convention (0 degrees
// from the right, 90 degrees from above). Falloff maps distance from the edge
// (0 at the edge, 1 at Width) to strength.
// Solid Color is a rim light: Tint is the light and no backdrop is read.
// Crescent measures Width along the light direction from each pixel to where it
// leaves the artwork, so the lit band follows the silhouette like an offset rim.
enum class LightWrapSource : std::uint8_t { artwork_behind, object, solid_color };
enum class LightWrapDirection : std::uint8_t { all_edges, angle, toward_point };
enum class LightWrapShape : std::uint8_t { edge_band, crescent };
inline constexpr std::array<std::string_view, 3> light_wrap_source_names{"artwork_behind", "object", "solid_color"};
inline constexpr std::array<std::string_view, 3> light_wrap_source_labels{"Artwork Behind", "Image / Live Object", "Solid Color"};
inline constexpr std::array<std::string_view, 2> light_wrap_shape_names{"edge_band", "crescent"};
inline constexpr std::array<std::string_view, 2> light_wrap_shape_labels{"Edge Band", "Crescent"};
inline constexpr std::array<std::string_view, 3> light_wrap_direction_names{"all_edges", "angle", "toward_point"};
inline constexpr std::array<std::string_view, 3> light_wrap_direction_labels{"All Edges", "Angle", "Toward Point"};
[[nodiscard]] std::string_view light_wrap_enum_name(LightWrapSource) noexcept;
[[nodiscard]] std::string_view light_wrap_enum_name(LightWrapDirection) noexcept;
[[nodiscard]] std::string_view light_wrap_enum_name(LightWrapShape) noexcept;
[[nodiscard]] std::optional<LightWrapSource> parse_light_wrap_source(std::string_view) noexcept;
[[nodiscard]] std::optional<LightWrapDirection> parse_light_wrap_direction(std::string_view) noexcept;
[[nodiscard]] std::optional<LightWrapShape> parse_light_wrap_shape(std::string_view) noexcept;

// MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL, DISPLAY SCALE, SUFFIX, FIELD TARGET, NEUTRAL
#define VECTO_LIGHT_WRAP_PROPERTIES(V) \
  V(width, 16., 0., 10000., "Width", 1., " px", true, 0.) \
  V(intensity, 1., 0., 10., "Intensity", 100., " %", true, 0.) \
  V(softness, 8., 0., 1000., "Softness", 1., " px", true, 0.) \
  V(threshold, 0., 0., 1., "Threshold", 100., " %", false, 0.) \
  V(threshold_softness, .1, 0., 1., "Threshold Softness", 100., " %", false, 0.) \
  V(saturation, 1., 0., 4., "Saturation", 100., " %", true, 1.) \
  V(line_protection, 0., 0., 1., "Protect Lines", 100., " %", true, 0.) \
  V(angle, 135., -3600., 3600., "Angle", 1., "\xC2\xB0", true, 0.) \
  V(spread, 90., 0., 180., "Spread", 1., "\xC2\xB0", true, 180.)

struct LightWrapSettings final {
  LightWrapSource source{LightWrapSource::artwork_behind};
  LightWrapDirection direction{LightWrapDirection::all_edges};
  LightWrapShape shape{LightWrapShape::edge_band};
  bool full_backdrop{};
  std::int32_t bands{};
#define VECTO_LIGHT_WRAP_MEMBER(MEMBER, DEFAULT, ...) double MEMBER{DEFAULT};
  VECTO_LIGHT_WRAP_PROPERTIES(VECTO_LIGHT_WRAP_MEMBER)
#undef VECTO_LIGHT_WRAP_MEMBER
  Color tint{255, 255, 255, 255};
  std::vector<SplineProfilePoint> falloff;
  friend bool operator==(const LightWrapSettings&, const LightWrapSettings&) = default;
};
struct LightWrapPatch final {
  std::optional<LightWrapSource> source;
  std::optional<LightWrapDirection> direction;
  std::optional<LightWrapShape> shape;
  std::optional<bool> full_backdrop;
  std::optional<std::int32_t> bands;
#define VECTO_LIGHT_WRAP_MEMBER(MEMBER, ...) std::optional<double> MEMBER;
  VECTO_LIGHT_WRAP_PROPERTIES(VECTO_LIGHT_WRAP_MEMBER)
#undef VECTO_LIGHT_WRAP_MEMBER
  std::optional<Color> tint;
  friend bool operator==(const LightWrapPatch&, const LightWrapPatch&) = default;
};
struct LightWrapProperty final {
  std::string_view id, label;
  double minimum, maximum, default_value, display_scale;
  std::string_view suffix;
  bool field_target;
  double neutral;
  double LightWrapSettings::*member;
  std::optional<double> LightWrapPatch::*patch;
};
inline constexpr std::int32_t kLightWrapMaxBands = 16;
[[nodiscard]] std::span<const LightWrapProperty> light_wrap_properties() noexcept;
// Angle applies to Angle direction; Spread to directional edge bands; backdrop
// gathering (Softness, Threshold) to image sources.
[[nodiscard]] bool light_wrap_property_applies(const LightWrapSettings&, std::string_view property) noexcept;
[[nodiscard]] bool valid_light_wrap(const LightWrapSettings&) noexcept;
void apply_light_wrap_patch(LightWrapSettings&, const LightWrapPatch&);
[[nodiscard]] std::vector<SplineProfilePoint> default_light_wrap_falloff();
[[nodiscard]] std::string light_wrap_falloff_field(const Uuid& point, std::string_view field);
struct LightWrapFalloffProperties final {
  Uuid source_effect;
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  friend bool operator==(const LightWrapFalloffProperties&, const LightWrapFalloffProperties&) = default;
};
} // namespace vecto::core
