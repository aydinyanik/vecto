#pragma once
#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/halftone_intent.hpp"
#include "vecto/core/halftone_marks.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
// Halftone FX (Stylize): redraws its input as a screen of marks sized or chosen
// by the tone of each cell. Spacing is owner-local units; Angle rotates the
// screen and Rotation the marks (degrees). Each cell samples its input once at
// its center. Reveal shows the halftone in a stable random share of the cells
// and the untouched input in the others, whole cells at a time. Marks use Ink
// Color, or the cell's sampled color with Preserve Sampled Colors; space between
// marks is transparent. Shape Set references live on the effect entry
// (EffectEntry::halftone_shapes), not in these settings.
struct HalftoneFxSettings final {
  HalftoneShape shape{HalftoneShape::circle};
  HalftoneChannel channel{HalftoneChannel::luminosity};
  HalftoneGrid grid{HalftoneGrid::square};
  HalftoneGlyphOrder order{HalftoneGlyphOrder::density};
  HalftoneGlyphFit fit{HalftoneGlyphFit::tone};
  bool invert{true};
  bool preserve_colors{};
  Color ink{0, 0, 0, 255};
  double spacing{8};
  double size{1};
  double rotation{0};
  double angle{45};
  double jitter{0};
  double reveal{1};
  double cycle{0};
  double cycle_rate{12};
  std::int32_t seed{};
  std::string characters{kHalftoneDefaultCharacters};
  std::string font_family{kHalftoneDefaultFontFamily};
  std::string font_style{kHalftoneDefaultFontStyle};
  friend bool operator==(const HalftoneFxSettings&, const HalftoneFxSettings&) = default;
};

struct HalftoneFxPatch final {
  std::optional<HalftoneShape> shape;
  std::optional<HalftoneChannel> channel;
  std::optional<HalftoneGrid> grid;
  std::optional<HalftoneGlyphOrder> order;
  std::optional<HalftoneGlyphFit> fit;
  std::optional<bool> invert, preserve_colors;
  std::optional<Color> ink;
  std::optional<double> spacing, size, rotation, angle, jitter, reveal, cycle, cycle_rate;
  std::optional<std::int32_t> seed;
  std::optional<std::string> characters, font_family, font_style;
  friend bool operator==(const HalftoneFxPatch&, const HalftoneFxPatch&) = default;
};

// The FX's numeric parameters. Field targets are sampled once per cell at its
// lattice center; Angle and Cycle Rate shape the whole screen and take no Fields.
struct HalftoneFxParameter final {
  std::string_view property, label;
  double HalftoneFxSettings::* member;
  std::optional<double> HalftoneFxPatch::* patch;
  double minimum, maximum, neutral, display_scale;
  std::string_view suffix;
  bool field_target;
};
inline constexpr std::array<HalftoneFxParameter, 8> kHalftoneFxParameters{{
    {"halftone.spacing", "Spacing", &HalftoneFxSettings::spacing, &HalftoneFxPatch::spacing,
        1, 1000, 1, 1, "", false},
    {"halftone.size", "Mark Size", &HalftoneFxSettings::size, &HalftoneFxPatch::size,
        0, 4, 0, 100, " %", true},
    {"halftone.rotation", "Mark Rotation", &HalftoneFxSettings::rotation, &HalftoneFxPatch::rotation,
        -3600, 3600, 0, 1, "°", true},
    {"halftone.angle", "Screen Angle", &HalftoneFxSettings::angle, &HalftoneFxPatch::angle,
        -3600, 3600, 0, 1, "°", false},
    {"halftone.jitter", "Jitter", &HalftoneFxSettings::jitter, &HalftoneFxPatch::jitter,
        0, 1, 0, 100, " %", true},
    {"halftone.reveal", "Reveal", &HalftoneFxSettings::reveal, &HalftoneFxPatch::reveal,
        0, 1, 0, 100, " %", true},
    {"halftone.cycle", "Cycle", &HalftoneFxSettings::cycle, &HalftoneFxPatch::cycle,
        0, 1, 0, 100, " %", true},
    {"halftone.cycle_rate", "Cycle Rate", &HalftoneFxSettings::cycle_rate, &HalftoneFxPatch::cycle_rate,
        0, 120, 0, 1, " /s", false},
}};
inline constexpr std::string_view kHalftoneFxReveal{"halftone.reveal"};
inline constexpr std::string_view kHalftoneFxShapesField{"halftone.shapes"};
inline constexpr std::int32_t kHalftoneFxSeedMax = 2147483647;

// The FX's mark choices: the built-in shapes plus Characters and Shape Set. A
// single custom shape is a one-entry Shape Set, so Custom is not offered.
[[nodiscard]] bool halftone_fx_shape_allowed(HalftoneShape) noexcept;
[[nodiscard]] bool halftone_fx_uses_glyphs(const HalftoneFxSettings&) noexcept;
// Whether glyph cycling changes the picture over time: a glyph mark, a positive
// Cycle Rate, and a Cycle amount or Fields that may drive it.
[[nodiscard]] bool halftone_fx_time_driven(const HalftoneFxSettings&, bool has_fields) noexcept;
// Whether a parameter or choice is relevant to the current settings (inspector
// visibility and Field target lists).
[[nodiscard]] bool halftone_fx_parameter_applies(const HalftoneFxSettings&, std::string_view property) noexcept;
void apply_halftone_fx_patch(HalftoneFxSettings&, const HalftoneFxPatch&);
[[nodiscard]] bool valid_halftone_fx(const HalftoneFxSettings&) noexcept;
// At most kHalftoneMaxGlyphs distinct object IDs.
[[nodiscard]] bool valid_halftone_shape_list(const std::vector<Uuid>&) noexcept;
} // namespace vecto::core
