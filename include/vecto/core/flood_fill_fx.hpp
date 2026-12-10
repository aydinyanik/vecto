#pragma once
#include "vecto/core/normal_map.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
// Flood Fill (FX > Texture) finds each separate shape (island) of the input and gives
// it one value (docs/features/texture-maps.md section 6). Mask islands are the
// four-connected pixels whose Source Channel is above Threshold; Color islands join
// touching pixels within Color Tolerance in OKLab. Islands smaller than Minimum Area
// and every other pixel output black, and the input's alpha is kept. Random values
// hash Seed with the island's centroid rounded to whole owner-local units
// (Pattern-local inside a wrapping Pattern), so they do not depend on resolution.
enum class FloodFillIslands : std::uint8_t { mask, color };
enum class FloodFillOutput : std::uint8_t { random_gray, random_color, gradient, size, center };

template <class T> inline constexpr auto flood_fill_enum_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto flood_fill_enum_names<FloodFillIslands> =
    std::array<std::string_view, 2>{"mask", "color"};
template <> inline constexpr auto flood_fill_enum_names<FloodFillOutput> =
    std::array<std::string_view, 5>{"random_gray", "random_color", "gradient", "size", "center"};
inline constexpr std::array<std::string_view, 2> kFloodFillIslandsLabels{"Mask", "Color"};
inline constexpr std::array<std::string_view, 5> kFloodFillOutputLabels{
    "Random Gray", "Random Color", "Gradient", "Size", "Center"};

template <class T> constexpr std::string_view flood_fill_enum_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < flood_fill_enum_names<T>.size() ? flood_fill_enum_names<T>[index] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_flood_fill_enum(std::string_view text) noexcept {
  for (std::size_t i = 0; i < flood_fill_enum_names<T>.size(); ++i)
    if (flood_fill_enum_names<T>[i] == text) return static_cast<T>(i);
  return std::nullopt;
}

inline constexpr std::int32_t kFloodFillMaxSeed = 2147483647;

struct FloodFillSettings final {
  FloodFillIslands islands{FloodFillIslands::mask};
  NormalMapSource source{NormalMapSource::luma};
  double threshold{0.5};
  double color_tolerance{0.05};  // OKLab distance; the inspector shows percent.
  double minimum_area{};         // Owner-local square units.
  FloodFillOutput output{FloodFillOutput::random_gray};
  double angle{};                // Degrees.
  double angle_variation{};      // Degrees, plus or minus.
  std::int32_t seed{};
  friend bool operator==(const FloodFillSettings&, const FloodFillSettings&) = default;
};

struct FloodFillPatch final {
  std::optional<FloodFillIslands> islands;
  std::optional<NormalMapSource> source;
  std::optional<double> threshold;
  std::optional<double> color_tolerance;
  std::optional<double> minimum_area;
  std::optional<FloodFillOutput> output;
  std::optional<double> angle;
  std::optional<double> angle_variation;
  std::optional<std::int32_t> seed;
  friend bool operator==(const FloodFillPatch&, const FloodFillPatch&) = default;
};

struct FloodFillParameter final {
  std::string_view property, label;
  double FloodFillSettings::* member;
  std::optional<double> FloodFillPatch::* patch;
  double minimum, maximum, neutral;
};
inline constexpr std::array<FloodFillParameter, 5> kFloodFillParameters{{
    {"flood_fill.threshold", "Threshold", &FloodFillSettings::threshold, &FloodFillPatch::threshold, 0, 1, .5},
    {"flood_fill.color_tolerance", "Color Tolerance", &FloodFillSettings::color_tolerance,
     &FloodFillPatch::color_tolerance, 0, 1, 0},
    {"flood_fill.minimum_area", "Minimum Area", &FloodFillSettings::minimum_area, &FloodFillPatch::minimum_area,
     0, 1e8, 0},
    {"flood_fill.angle", "Angle", &FloodFillSettings::angle, &FloodFillPatch::angle, -3600, 3600, 0},
    {"flood_fill.angle_variation", "Angle Variation", &FloodFillSettings::angle_variation,
     &FloodFillPatch::angle_variation, 0, 180, 0},
}};
inline constexpr std::string_view kFloodFillSeedProperty = "flood_fill.seed";

// Threshold is a per-pixel Field target; Angle and Angle Variation read their Field
// at each island's centroid. Color Tolerance and Minimum Area decide whole islands
// and take no Field, like Remove Small Details.
[[nodiscard]] bool flood_fill_field_target(std::string_view property) noexcept;
// Whether a setting affects the result for these settings: Source Channel and
// Threshold need Mask islands, Color Tolerance Color islands, and the angles Gradient.
[[nodiscard]] bool flood_fill_parameter_applies(const FloodFillSettings&, std::string_view property) noexcept;
void apply_flood_fill_patch(FloodFillSettings&, const FloodFillPatch&);
[[nodiscard]] bool valid_flood_fill(const FloodFillSettings&) noexcept;
} // namespace vecto::core
