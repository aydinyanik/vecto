#pragma once

#include "vecto/core/document_primitives.hpp"
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class ColorSimplifyMode { smooth, regions };
enum class ColorSimplifyOutput { filled, boundaries, filled_outlines };
inline constexpr std::array<std::string_view, 2> color_simplify_mode_names{"smooth", "regions"};
inline constexpr std::array<std::string_view, 2> color_simplify_mode_labels{"Smooth", "Regions"};
inline constexpr std::array<std::string_view, 3> color_simplify_output_names{"filled", "boundaries", "filled_outlines"};
inline constexpr std::array<std::string_view, 3> color_simplify_output_labels{"Filled", "Boundaries Only", "Filled + Outlines"};
[[nodiscard]] std::string_view color_simplify_mode_name(ColorSimplifyMode) noexcept;
[[nodiscard]] std::string_view color_simplify_output_name(ColorSimplifyOutput) noexcept;
[[nodiscard]] std::optional<ColorSimplifyMode> parse_color_simplify_mode(std::string_view) noexcept;
[[nodiscard]] std::optional<ColorSimplifyOutput> parse_color_simplify_output(std::string_view) noexcept;

struct ColorSimplifySettings final {
  ColorSimplifyMode mode{ColorSimplifyMode::smooth};
  ColorSimplifyOutput output{ColorSimplifyOutput::filled};
  double radius{100};                // Owner-local distance, independent of viewport zoom.
  double color_tolerance{.25};       // Weighted OKLab distance; never clamps artwork RGB.
  double merge_tolerance{.04};
  double minimum_region_size{16};    // Owner-local square units, not preview texels.
  double lightness{2}, chroma{1};
  double edge_protection{.5};
  double temporal_stability{.5};
  double outline_width{1};
  Color outline_color{0, 0, 0, 255};
  friend bool operator==(const ColorSimplifySettings&, const ColorSimplifySettings&) = default;
};
struct ColorSimplifyPatch final {
  std::optional<ColorSimplifyMode> mode;
  std::optional<ColorSimplifyOutput> output;
  std::optional<double> radius, color_tolerance, merge_tolerance, minimum_region_size;
  std::optional<double> lightness, chroma, edge_protection, temporal_stability, outline_width;
  std::optional<Color> outline_color;
  friend bool operator==(const ColorSimplifyPatch&, const ColorSimplifyPatch&) = default;
};
struct ColorSimplifyParameter final {
  std::string_view property, label, tooltip;
  double ColorSimplifySettings::* member;
  std::optional<double> ColorSimplifyPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
  bool spatial;
};
inline constexpr std::array<ColorSimplifyParameter, 9> kColorSimplifyParameters{{
    {"color_simplify.radius", "Detail Radius", "Neighborhood radius in local units. Supports spatial Fields.",
      &ColorSimplifySettings::radius, &ColorSimplifyPatch::radius, 0, 100, 0, 1, 1, true},
    {"color_simplify.color_tolerance", "Color Similarity", "Perceptual distance accepted by mean shift. Higher values simplify more colors.",
      &ColorSimplifySettings::color_tolerance, &ColorSimplifyPatch::color_tolerance, 0, 1, 0, 100, 1, true},
    {"color_simplify.merge_tolerance", "Merge Similarity", "Group touching colors into bounded perceptual ranges. Also controls Smooth outlines. Global to the region graph.",
      &ColorSimplifySettings::merge_tolerance, &ColorSimplifyPatch::merge_tolerance, 0, 1, 0, 100, 1, false},
    {"color_simplify.minimum_region_size", "Minimum Region Size", "Merge small islands into the most similar touching region. Local square units; transparent gaps stay separate.",
      &ColorSimplifySettings::minimum_region_size, &ColorSimplifyPatch::minimum_region_size, 0, 1000000, 0, 1, 1, false},
    {"color_simplify.lightness", "Lightness Weight", "Importance of perceptual lightness when comparing colors.",
      &ColorSimplifySettings::lightness, &ColorSimplifyPatch::lightness, 0, 2, 1, 100, 1, false},
    {"color_simplify.chroma", "Chroma Weight", "Importance of perceptual color differences when comparing colors.",
      &ColorSimplifySettings::chroma, &ColorSimplifyPatch::chroma, 0, 2, 1, 100, 1, false},
    {"color_simplify.edge_protection", "Edge Protection", "Resist crossing source-image edges while shifting the neighborhood. Supports spatial Fields.",
      &ColorSimplifySettings::edge_protection, &ColorSimplifyPatch::edge_protection, 0, 1, 0, 100, 1, true},
    {"color_simplify.temporal_stability", "Temporal Stability", "Motion-matched color modes from the preceding frame. Rejects cuts and uncovered pixels; independent of playback history.",
      &ColorSimplifySettings::temporal_stability, &ColorSimplifyPatch::temporal_stability, 0, 1, 0, 100, 1, false},
    {"color_simplify.outline_width", "Outline Width", "Region boundary width in local units.",
      &ColorSimplifySettings::outline_width, &ColorSimplifyPatch::outline_width, 0, 20, 0, 1, 1, false},
}};
[[nodiscard]] bool color_simplify_parameter_applies(const ColorSimplifySettings&, std::string_view) noexcept;
void apply_color_simplify_patch(ColorSimplifySettings&, const ColorSimplifyPatch&);
[[nodiscard]] bool valid_color_simplify(const ColorSimplifySettings&) noexcept;
} // namespace vecto::core
