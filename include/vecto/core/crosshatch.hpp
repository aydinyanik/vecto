#pragma once
#include "vecto/core/color.hpp"
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class CrosshatchInk { black, sample_image, custom };
enum class CrosshatchTone { luminance, value, lightness, saturation, hue, red, green, blue, alpha };
enum class CrosshatchDirection { luminance, value, lightness, saturation, hue, red, green, blue, alpha, rgb };
enum class CrosshatchAnchoring { object, camera, optical_flow };
// Hatch draws pen marks on paper; Paint covers the image with wide brush strokes
// colored from it, coarse to fine.
enum class CrosshatchMode { hatch, paint };
// The brush system's procedural grains (core::BrushTexture), applied along each
// Paint stroke; None leaves the strokes untextured.
enum class CrosshatchBrushTexture { none, grain, chalk, charcoal, soft, dry, watercolor, crayon };
template <class T> inline constexpr auto crosshatch_names = std::array<std::string_view, 0>{};
template <class T> inline constexpr auto crosshatch_labels = std::array<std::string_view, 0>{};
template <> inline constexpr auto crosshatch_names<CrosshatchInk> =
    std::array<std::string_view,3>{"black","sample_image","custom"};
template <> inline constexpr auto crosshatch_labels<CrosshatchInk> =
    std::array<std::string_view,3>{"Black","Sample Image","Custom"};
template <> inline constexpr auto crosshatch_names<CrosshatchTone> =
    std::array<std::string_view,9>{"luminance","value","lightness","saturation","hue","red","green","blue","alpha"};
template <> inline constexpr auto crosshatch_labels<CrosshatchTone> =
    std::array<std::string_view,9>{"Luminance","Value","HSL Lightness","Saturation","Hue","Red","Green","Blue","Alpha"};
template <> inline constexpr auto crosshatch_names<CrosshatchDirection> =
    std::array<std::string_view,10>{"luminance","value","lightness","saturation","hue","red","green","blue","alpha","rgb"};
template <> inline constexpr auto crosshatch_labels<CrosshatchDirection> =
    std::array<std::string_view,10>{"Luminance","Value","HSL Lightness","Saturation","Hue","Red","Green","Blue","Alpha","RGB Color"};
template <> inline constexpr auto crosshatch_names<CrosshatchAnchoring> =
    std::array<std::string_view,3>{"object","camera","optical_flow"};
template <> inline constexpr auto crosshatch_labels<CrosshatchAnchoring> =
    std::array<std::string_view,3>{"Object","Follow Camera","Follow Optical Flow"};
template <> inline constexpr auto crosshatch_names<CrosshatchMode> =
    std::array<std::string_view,2>{"hatch","paint"};
template <> inline constexpr auto crosshatch_labels<CrosshatchMode> =
    std::array<std::string_view,2>{"Hatch","Paint"};
template <> inline constexpr auto crosshatch_names<CrosshatchBrushTexture> =
    std::array<std::string_view,8>{"none","grain","chalk","charcoal","soft","dry","watercolor","crayon"};
template <> inline constexpr auto crosshatch_labels<CrosshatchBrushTexture> =
    std::array<std::string_view,8>{"None","Grain","Chalk","Charcoal","Soft","Dry","Watercolor","Crayon"};
template <class T> constexpr std::string_view crosshatch_name(T value) noexcept {
  const auto i=static_cast<std::size_t>(value);
  return i<crosshatch_names<T>.size() ? crosshatch_names<T>[i] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_crosshatch(std::string_view text) noexcept {
  for (std::size_t i=0;i<crosshatch_names<T>.size();++i)
    if (text==crosshatch_names<T>[i]) return static_cast<T>(i);
  return std::nullopt;
}
struct CrosshatchSettings final {
  double length{45};
  double scale{5};
  double width{1};
  double spacing{3};
  double angle{45};
  double following{0.25};
  double irregularity{0.25};
  double clustering{0}, overlap{0.28};
  double color_averaging{1.5};
  // Paint mode: the widest pass's brush width, how readily finer passes fill
  // detailed areas, and how strongly the brush texture breaks up each stroke.
  double brush_width{12};
  double detail{0.5};
  double texture_strength{0.6};
  CrosshatchMode mode{CrosshatchMode::hatch};
  CrosshatchBrushTexture texture{CrosshatchBrushTexture::dry};
  CrosshatchInk ink_color{CrosshatchInk::black};
  Color ink_custom{0, 0, 0, 255};  // Custom ink; its alpha scales stroke opacity.
  bool strokes_only{};  // Transparent between strokes instead of white.
  CrosshatchTone tone_source{CrosshatchTone::value};
  CrosshatchDirection direction_source{CrosshatchDirection::rgb};
  bool tone_invert{}, direction_invert{};
  CrosshatchAnchoring anchoring{CrosshatchAnchoring::camera};
  friend bool operator==(const CrosshatchSettings&, const CrosshatchSettings&) = default;
};
struct CrosshatchPatch final {
  std::optional<double> length, scale, width, spacing, angle, following, irregularity, clustering, overlap;
  std::optional<double> color_averaging;
  std::optional<double> brush_width, detail, texture_strength;
  std::optional<CrosshatchMode> mode;
  std::optional<CrosshatchBrushTexture> texture;
  std::optional<CrosshatchInk> ink_color;
  std::optional<Color> ink_custom;
  std::optional<bool> strokes_only;
  std::optional<CrosshatchTone> tone_source;
  std::optional<CrosshatchDirection> direction_source;
  std::optional<bool> tone_invert, direction_invert;
  std::optional<CrosshatchAnchoring> anchoring;
  friend bool operator==(const CrosshatchPatch&, const CrosshatchPatch&) = default;
};
struct CrosshatchParameter final {
  std::string_view property, label;
  double CrosshatchSettings::* member;
  std::optional<double> CrosshatchPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
};
inline constexpr std::array<CrosshatchParameter, 13> kCrosshatchParameters{{
    {"crosshatch.length", "Stroke Length", &CrosshatchSettings::length, &CrosshatchPatch::length, 2, 80, 2, 1, 1},
    {"crosshatch.scale", "Flow Scale", &CrosshatchSettings::scale, &CrosshatchPatch::scale, 0.5, 64, 0.5, 1, 1},
    {"crosshatch.width", "Pen Width", &CrosshatchSettings::width, &CrosshatchPatch::width, 0.1, 8, 0.1, 1, 1},
    {"crosshatch.spacing", "Spacing", &CrosshatchSettings::spacing, &CrosshatchPatch::spacing, 2, 32, 2, 1, 1},
    {"crosshatch.angle", "Angle", &CrosshatchSettings::angle, &CrosshatchPatch::angle, -180, 180, 0, 1, 1},
    {"crosshatch.following", "Form Following", &CrosshatchSettings::following, &CrosshatchPatch::following, 0, 1, 0, 100, 1},
    {"crosshatch.irregularity", "Irregularity", &CrosshatchSettings::irregularity, &CrosshatchPatch::irregularity, 0, 1, 0, 100, 1},
    {"crosshatch.clustering", "Clustering", &CrosshatchSettings::clustering, &CrosshatchPatch::clustering, 0, 1, 0, 100, 1},
    {"crosshatch.overlap", "Stroke Overlap", &CrosshatchSettings::overlap, &CrosshatchPatch::overlap, 0, 0.9, 0, 100, 1},
    {"crosshatch.color_averaging", "Color Averaging", &CrosshatchSettings::color_averaging, &CrosshatchPatch::color_averaging, 0, 16, 0, 1, 1},
    {"crosshatch.brush_width", "Brush Width", &CrosshatchSettings::brush_width, &CrosshatchPatch::brush_width, 1, 64, 1, 1, 1},
    {"crosshatch.detail", "Detail", &CrosshatchSettings::detail, &CrosshatchPatch::detail, 0, 1, 0, 100, 1},
    {"crosshatch.texture_strength", "Texture Strength", &CrosshatchSettings::texture_strength, &CrosshatchPatch::texture_strength, 0, 1, 0, 100, 1},
}};
void apply_crosshatch_patch(CrosshatchSettings&, const CrosshatchPatch&);
[[nodiscard]] bool valid_crosshatch(const CrosshatchSettings&) noexcept;
} // namespace vecto::core
