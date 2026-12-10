#pragma once
#include "vecto/core/color.hpp"
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
// Inked outlines from film or images: edge-preserving simplification, flow-aligned
// edge detection in OKLab plus alpha, linked strokes with hysteresis and a
// minimum length, then constant-weight strokes with tapered ends drawn at an
// authored width. Lengths are in document units.
enum class InkLinesColor { solid, darkened_source };
inline constexpr auto ink_lines_color_names = std::array<std::string_view, 2>{"solid", "darkened_source"};
inline constexpr auto ink_lines_color_labels = std::array<std::string_view, 2>{"Solid", "Darkened Source"};
constexpr std::string_view ink_lines_color_name(InkLinesColor value) noexcept {
  const auto i = static_cast<std::size_t>(value);
  return i < ink_lines_color_names.size() ? ink_lines_color_names[i] : std::string_view{};
}
constexpr std::optional<InkLinesColor> parse_ink_lines_color(std::string_view text) noexcept {
  for (std::size_t i = 0; i < ink_lines_color_names.size(); ++i)
    if (text == ink_lines_color_names[i]) return static_cast<InkLinesColor>(i);
  return std::nullopt;
}
struct InkLinesSettings final {
  double width{2.5};              // Base stroke width.
  double threshold{0.08};         // OKLab lightness/color step that starts a line.
  double detail_size{1.25};       // Edge-detection scale; larger ignores fine detail.
  double simplify{2.0};           // Edge-preserving smoothing radius before detection.
  double color_edges{0.5};        // Weight of hue/chroma edges against lightness edges.
  double coherence{3.0};          // Edge-direction smoothing and along-stroke integration.
  double min_length{6.0};         // Shorter linked strokes are dropped.
  double taper{10.0};             // Length over which stroke ends thin out.
  double weight_variation{0.5};   // Weak edges draw thinner lines.
  double shadow_weight{0.35};     // Extra weight on the darker side of each line.
  double silhouette{1.75};        // Width multiplier for transparency boundaries; 0 hides them.
  double darken{0.6};             // Darkened Source: how much the sampled color darkens.
  double temporal_stability{0.5}; // Strokes agreed over motion-matched neighbouring frames.
  InkLinesColor color_source{InkLinesColor::solid};
  Color color{20, 16, 14, 255};
  bool lines_only{};
  friend bool operator==(const InkLinesSettings&, const InkLinesSettings&) = default;
};
struct InkLinesPatch final {
  std::optional<double> width, threshold, detail_size, simplify, color_edges, coherence, min_length, taper,
      weight_variation, shadow_weight, silhouette, darken, temporal_stability;
  std::optional<InkLinesColor> color_source;
  std::optional<Color> color;
  std::optional<bool> lines_only;
  friend bool operator==(const InkLinesPatch&, const InkLinesPatch&) = default;
};
struct InkLinesParameter final {
  std::string_view property, label;
  double InkLinesSettings::* member;
  std::optional<double> InkLinesPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
  bool length; // Document-unit length, scaled to raster pixels by the renderer.
};
inline constexpr std::array<InkLinesParameter, 13> kInkLinesParameters{{
    {"ink_lines.width", "Line Width", &InkLinesSettings::width, &InkLinesPatch::width, 0.1, 32, 0.1, 1, 0.1, true},
    {"ink_lines.threshold", "Threshold", &InkLinesSettings::threshold, &InkLinesPatch::threshold, 0.005, 1, 1, 100, 0.5, false},
    {"ink_lines.detail_size", "Detail Size", &InkLinesSettings::detail_size, &InkLinesPatch::detail_size, 0.5, 8, 0.5, 1, 0.1, true},
    {"ink_lines.simplify", "Simplify", &InkLinesSettings::simplify, &InkLinesPatch::simplify, 0, 16, 0, 1, 0.1, true},
    {"ink_lines.color_edges", "Color Edges", &InkLinesSettings::color_edges, &InkLinesPatch::color_edges, 0, 1, 0, 100, 1, false},
    {"ink_lines.coherence", "Coherence", &InkLinesSettings::coherence, &InkLinesPatch::coherence, 0.5, 32, 0.5, 1, 0.1, true},
    {"ink_lines.min_length", "Minimum Length", &InkLinesSettings::min_length, &InkLinesPatch::min_length, 0, 64, 0, 1, 0.5, true},
    {"ink_lines.taper", "Taper", &InkLinesSettings::taper, &InkLinesPatch::taper, 0, 64, 0, 1, 0.5, true},
    {"ink_lines.weight_variation", "Weight Variation", &InkLinesSettings::weight_variation, &InkLinesPatch::weight_variation, 0, 1, 0, 100, 1, false},
    {"ink_lines.shadow_weight", "Shadow Side Weight", &InkLinesSettings::shadow_weight, &InkLinesPatch::shadow_weight, 0, 1, 0, 100, 1, false},
    {"ink_lines.silhouette", "Silhouette Width", &InkLinesSettings::silhouette, &InkLinesPatch::silhouette, 0, 4, 1, 100, 1, false},
    {"ink_lines.darken", "Darken", &InkLinesSettings::darken, &InkLinesPatch::darken, 0, 1, 0, 100, 1, false},
    {"ink_lines.temporal_stability", "Temporal Stability", &InkLinesSettings::temporal_stability,
        &InkLinesPatch::temporal_stability, 0, 1, 0, 100, 1, false},
}};
void apply_ink_lines_patch(InkLinesSettings&, const InkLinesPatch&);
[[nodiscard]] bool valid_ink_lines(const InkLinesSettings&) noexcept;
// Frames on each side of the current one that Temporal Stability matches: three at
// full Stability, one while dragging, none when off.
inline constexpr int kInkLinesTemporalReach = 3;
[[nodiscard]] int ink_lines_temporal_reach(double stability_support, bool interactive) noexcept;
// Outward reach of silhouette strokes beyond the source, in document units.
[[nodiscard]] double ink_lines_reach(const InkLinesSettings&, double width) noexcept;
} // namespace vecto::core
