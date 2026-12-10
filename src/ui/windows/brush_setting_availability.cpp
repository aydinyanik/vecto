#include "brush_setting_availability.hpp"

#include "vecto/core/brush_behavior.hpp"

#include <algorithm>
#include <array>

namespace vecto::ui::windows {
namespace {

// Settings of stamped brushes: an Art Brush stretches one piece of artwork over
// the stroke, so nothing is spaced, repeated, picked per stamp or glazed.
constexpr std::array<std::string_view, 9> kStampedFields{
    "brush_spacing",      "brush_shape_count", "brush_shape_count_jitter",
    "brush_variants",     "brush_flip_x_jitter", "brush_flip_y_jitter",
    "brush_texture",      "brush_texture_amount", "brush_rendering",
};

// Amounts that still count while a Control drives their row: Size scales the
// mapped range, Opacity caps Paint Layer strokes, and pattern ribbons on Paint
// Layers read Spacing and Secondary mix directly.
constexpr std::array<std::string_view, 4> kAmountsKeptWhenDriven{
    "stroke_width", "opacity", "brush_spacing", "brush_secondary_mix",
};

bool stamped_setting(std::string_view field) {
  return std::ranges::find(kStampedFields, field) != kStampedFields.end() ||
      field.starts_with("brush.mapping.spacing.");
}

// A Standard Stroke uses only its width, opacity and color; pen input
// processing happens before any brush is built.
bool standard_stroke_setting(std::string_view field) {
  return field == "stroke_width" || field == "opacity" || field == "color" || field == "brush_family" ||
      field.starts_with("brush.pen.");
}

// Paint Layers draw an Art Brush as a ribbon only when it has artwork and does
// not mix with canvas paint; otherwise it paints tip dabs, which are stamped.
bool stretched_artwork(const core::AppearanceEntry& brush) {
  if (brush.brush_family != core::BrushFamily::art || brush.brush_behavior.get().wet.mixing) return false;
  return std::ranges::any_of(brush.brush_art, [](const core::BrushArtShape& shape) {
    return shape.part == core::BrushTilePart::middle;
  });
}

}  // namespace

QString brush_setting_unavailable_help(const core::AppearanceEntry& brush, std::string_view field,
                                       bool driven_amount) {
  if (brush.brush_family == core::BrushFamily::none) {
    if (standard_stroke_setting(field)) return {};
    return stamped_setting(field) ? QStringLiteral("BrushSettingNeedsStampedBrush")
                                  : QStringLiteral("BrushSettingNeedsBrush");
  }
  if (stamped_setting(field) && stretched_artwork(brush)) return QStringLiteral("BrushSettingArtBrush");
  const bool kept = std::ranges::find(kAmountsKeptWhenDriven, field) != kAmountsKeptWhenDriven.end();
  if (driven_amount && !kept) return QStringLiteral("BrushSettingAmountDriven");
  return {};
}

}  // namespace vecto::ui::windows
