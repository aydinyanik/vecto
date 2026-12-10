#pragma once
#include <array>
#include <optional>

namespace vecto::core {
// Local tonal recovery; radii are owner-local units, other values are ratios.
struct ShadowsHighlightsSettings final {
  double shadow_amount{0};
  double shadow_width{0.5};
  double shadow_radius{30};
  double highlight_amount{0};
  double highlight_width{0.5};
  double highlight_radius{30};
  double color_correction{0};
  double midtone_contrast{0};
  double black_clip{0};
  double white_clip{0};
  friend bool operator==(const ShadowsHighlightsSettings&, const ShadowsHighlightsSettings&) = default;
};
struct ShadowsHighlightsPatch final {
  std::optional<double> shadow_amount{};
  std::optional<double> shadow_width{};
  std::optional<double> shadow_radius{};
  std::optional<double> highlight_amount{};
  std::optional<double> highlight_width{};
  std::optional<double> highlight_radius{};
  std::optional<double> color_correction{};
  std::optional<double> midtone_contrast{};
  std::optional<double> black_clip{};
  std::optional<double> white_clip{};
  friend bool operator==(const ShadowsHighlightsPatch&, const ShadowsHighlightsPatch&) = default;
};
struct ShadowsHighlightsField final {
  const char* property;
  const char* label;
  double ShadowsHighlightsSettings::* member;
  std::optional<double> ShadowsHighlightsPatch::* patch;
  double minimum, maximum, display_scale;
  const char* help;
};
inline constexpr std::array<ShadowsHighlightsField, 10> shadows_highlights_fields{{
  {"shadows_highlights.shadow_amount", "Shadow Amount", &ShadowsHighlightsSettings::shadow_amount, &ShadowsHighlightsPatch::shadow_amount, -1, 1, 100,
    "Adjusts locally dark tones from -100 to 100%. Positive values lighten shadows; negative values deepen them. Zero leaves shadows unchanged."},
  {"shadows_highlights.shadow_width", "Shadow Tonal Width", &ShadowsHighlightsSettings::shadow_width, &ShadowsHighlightsPatch::shadow_width, 0, 1, 100,
    "Range of dark tones affected, in percent. Narrow values select deep shadows; larger values extend into midtones."},
  {"shadows_highlights.shadow_radius", "Shadow Radius", &ShadowsHighlightsSettings::shadow_radius, &ShadowsHighlightsPatch::shadow_radius, 0, 1000, 1,
    "Size of the shadow analysis neighborhood in object-local units. Fields vary the actual neighborhood radius."},
  {"shadows_highlights.highlight_amount", "Highlight Amount", &ShadowsHighlightsSettings::highlight_amount, &ShadowsHighlightsPatch::highlight_amount, -1, 1, 100,
    "Adjusts locally bright tones from -100 to 100%. Positive values darken highlights; negative values brighten them. Zero leaves highlights unchanged."},
  {"shadows_highlights.highlight_width", "Highlight Tonal Width", &ShadowsHighlightsSettings::highlight_width, &ShadowsHighlightsPatch::highlight_width, 0, 1, 100,
    "Range of bright tones affected, in percent. Narrow values select the brightest highlights; larger values extend into midtones."},
  {"shadows_highlights.highlight_radius", "Highlight Radius", &ShadowsHighlightsSettings::highlight_radius, &ShadowsHighlightsPatch::highlight_radius, 0, 1000, 1,
    "Size of the highlight analysis neighborhood in object-local units. Independent of Shadow Radius; Fields vary the actual radius."},
  {"shadows_highlights.color_correction", "Color Correction", &ShadowsHighlightsSettings::color_correction, &ShadowsHighlightsPatch::color_correction, -1, 1, 100,
    "Restores saturation in recovered shadows and highlights. Negative values reduce saturation; zero preserves chroma."},
  {"shadows_highlights.midtone_contrast", "Midtone Contrast", &ShadowsHighlightsSettings::midtone_contrast, &ShadowsHighlightsPatch::midtone_contrast, -1, 1, 100,
    "Increases midtone contrast at positive values and softens it at negative values. Black and white endpoints remain fixed."},
  {"shadows_highlights.black_clip", "Black Clip", &ShadowsHighlightsSettings::black_clip, &ShadowsHighlightsPatch::black_clip, 0, 0.49, 100,
    "Percentage of input luminosity discarded below the black point. Zero disables black clipping; transparent pixels do not contribute."},
  {"shadows_highlights.white_clip", "White Clip", &ShadowsHighlightsSettings::white_clip, &ShadowsHighlightsPatch::white_clip, 0, 0.49, 100,
    "Percentage of input luminosity discarded above the white point. Zero disables white clipping; transparent pixels do not contribute."},
}};
void apply_shadows_highlights_patch(ShadowsHighlightsSettings&, const ShadowsHighlightsPatch&);
[[nodiscard]] bool unchanged_shadows_highlights(const ShadowsHighlightsSettings&, const ShadowsHighlightsPatch&);
[[nodiscard]] bool valid_shadows_highlights(const ShadowsHighlightsSettings&) noexcept;
} // namespace vecto::core
