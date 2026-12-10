#include "node_graph_fx_media_row_table.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/compression_cleanup.hpp"
#include "vecto/core/deflicker.hpp"
#include "vecto/core/display_effect.hpp"
#include "vecto/core/focus_blur.hpp"
#include "vecto/core/ink_lines.hpp"
#include "vecto/core/temporal_shift.hpp"
#include "vecto/core/video_denoise.hpp"

#include <array>
#include <span>
#include <string_view>
#include <vector>

namespace vecto::ui::windows {
namespace {
using T = core::EffectType;
using FxSetting = NodeGraphFxSetting;
using Shown = NodeGraphFxShown;
constexpr auto& kNone = kNodeGraphFxNone;

constexpr FxSetting when(FxSetting setting, Shown shown) {
  return node_graph_fx_when(setting, shown);
}

// Mode rows, as each FX's inspector shows them. The inspectors disable Auto Gain without Show
// Difference and the iris rows while an aperture artwork is set; a card hides them.
constexpr auto kDenoiseDifference = [](const core::EffectEntry& effect, std::string_view) {
  return effect.video_denoise.show_difference;
};
constexpr auto kInkDarkened = [](const core::EffectEntry& effect, std::string_view) {
  return effect.ink_lines.color_source == core::InkLinesColor::darkened_source;
};
constexpr auto kFocusIris = [](const core::EffectEntry& effect, std::string_view) {
  return !effect.lens_source;
};

// The inspectors' mode labels where core has none in a public table.
constexpr std::array<std::string_view, 2> kTemporalUnitLabels{"Frames", "Seconds"};
constexpr std::array<std::string_view, 4> kTemporalBoundaryLabels{"Hold", "Loop", "Ping-pong", "Transparent"};

// Shorthands for the per-kind number rows.
constexpr FxSetting temporal(std::string_view field, std::string_view label) {
  return {T::temporal_shift, field, label, "Temporal Shift"};
}
constexpr FxSetting inverse(T type) {
  return {type, "ocio.inverse", "Inverse", "Configuration"};
}
constexpr FxSetting cdl(std::string_view field, std::string_view label, std::string_view section) {
  return {T::ocio_cdl, field, label, section, kNone, kNone, 1, {}, .01, 4};
}
constexpr FxSetting denoise(std::string_view field, std::string_view label) {
  return {T::video_denoise, field, label, "Video Denoise", kNone, kNone, 100, " %", 1, 1};
}
constexpr FxSetting cleanup(std::string_view field, std::string_view label, std::string_view section,
                            double scale = 1, std::string_view suffix = {}) {
  return {T::compression_cleanup, field, label, section, kNone, kNone, scale, suffix, 1, 1};
}
constexpr FxSetting ink(std::string_view field, std::string_view label, std::string_view section, double step) {
  return {T::ink_lines, field, label, section, kNone, kNone, 1, {}, step, 1};
}
constexpr FxSetting ink_percent(std::string_view field, std::string_view label, std::string_view section,
                               double step = 1) {
  return {T::ink_lines, field, label, section, kNone, kNone, 100, " %", step, 1};
}
constexpr FxSetting deflicker(std::string_view field, std::string_view label, std::string_view section,
                              double scale = 100, std::string_view suffix = " %", double step = 1) {
  return {T::deflicker, field, label, section, kNone, kNone, scale, suffix, step, 1};
}
constexpr FxSetting lens(std::string_view field, std::string_view label, std::string_view section,
                         double scale, std::string_view suffix, double step, int decimals) {
  return {T::focus_blur, field, label, section, kNone, kNone, scale, suffix, step, decimals};
}

// Card order follows each inspector; the first section is its page title where the inspector
// starts without one. Config, color space, look and view names, the CDL import/export, the
// Depth Image and Aperture pickers, the aperture presets, the focus pipette, Display's presets
// and Video Denoise's Delta Keyer pairing stay in Attributes.
constexpr std::array kSettings{
    // Temporal Shift: Time Offset and Freeze At count the chosen Units.
    temporal("temporal_shift.offset", "Time Offset"),
    FxSetting{T::temporal_shift, "temporal_shift.units", "Units", "Temporal Shift", core::temporal_shift_units_names,
              kTemporalUnitLabels},
    temporal("temporal_shift.crossfade", "Crossfade"),
    temporal("temporal_shift.freeze", "Freeze Frame"),
    temporal("temporal_shift.freeze_at", "Freeze At"),
    FxSetting{T::temporal_shift, "temporal_shift.boundary", "Boundary", "Temporal Shift", core::temporal_boundary_names,
              kTemporalBoundaryLabels},

    // OCIO Color Space, Look and Display: only Inverse is a value; their names are pickers.
    inverse(T::ocio_color_space),
    inverse(T::ocio_look),
    inverse(T::ocio_display),

    // OCIO CDL
    inverse(T::ocio_cdl),
    cdl("ocio.slope_red", "Red", "Slope"),
    cdl("ocio.slope_green", "Green", "Slope"),
    cdl("ocio.slope_blue", "Blue", "Slope"),
    cdl("ocio.offset_red", "Red", "Offset"),
    cdl("ocio.offset_green", "Green", "Offset"),
    cdl("ocio.offset_blue", "Blue", "Offset"),
    cdl("ocio.power_red", "Red", "Power"),
    cdl("ocio.power_green", "Green", "Power"),
    cdl("ocio.power_blue", "Blue", "Power"),
    cdl("ocio.saturation", "Saturation", "CDL"),
    FxSetting{T::ocio_cdl, "ocio.cdl_no_clamp", "Extended Range", "CDL"},

    // Video Denoise
    FxSetting{T::video_denoise, "video_denoise.apply_to", "Apply To", "Video Denoise",
              core::video_denoise_apply_to_names, core::video_denoise_apply_to_labels},
    denoise("video_denoise.strength", "Strength"),
    denoise("video_denoise.chroma_strength", "Chroma Strength"),
    denoise("video_denoise.detail", "Detail"),
    FxSetting{T::video_denoise, "video_denoise.quality", "Quality", "Video Denoise",
              core::video_denoise_quality_names, core::video_denoise_quality_labels},
    FxSetting{T::video_denoise, "video_denoise.show_difference", "Show Difference", "Video Denoise"},
    when({T::video_denoise, "video_denoise.auto_gain", "Auto Gain", "Video Denoise"}, kDenoiseDifference),

    // Compression Cleanup: Edge Threshold shows 8-bit code values.
    cleanup("compression_cleanup.strength", "Strength", "Compression Cleanup", 100, " %"),
    cleanup("compression_cleanup.edge_threshold", "Edge Threshold", "Compression Cleanup", 255),
    cleanup("compression_cleanup.dering", "Dering", "Compression Cleanup", 100, " %"),
    cleanup("compression_cleanup.deband", "Deband", "Compression Cleanup", 100, " %"),
    cleanup("compression_cleanup.block_size", "Block Size", "Block Grid"),
    cleanup("compression_cleanup.offset_x", "Grid Offset X", "Block Grid"),
    cleanup("compression_cleanup.offset_y", "Grid Offset Y", "Block Grid"),

    // Ink Lines
    ink("ink_lines.width", "Line Width", "Lines", .1),
    ink_percent("ink_lines.threshold", "Threshold", "Lines", .5),
    ink("ink_lines.detail_size", "Detail Size", "Lines", .1),
    ink("ink_lines.simplify", "Simplify", "Lines", .1),
    ink_percent("ink_lines.color_edges", "Color Edges", "Lines"),
    ink("ink_lines.coherence", "Coherence", "Lines", .1),
    ink("ink_lines.min_length", "Minimum Length", "Strokes", .5),
    ink("ink_lines.taper", "Taper", "Strokes", .5),
    ink_percent("ink_lines.weight_variation", "Weight Variation", "Strokes"),
    ink_percent("ink_lines.shadow_weight", "Shadow Side Weight", "Strokes"),
    ink_percent("ink_lines.silhouette", "Silhouette Width", "Strokes"),
    ink_percent("ink_lines.temporal_stability", "Temporal Stability", "Strokes"),
    FxSetting{T::ink_lines, "ink_lines.color_source", "Color Source", "Color", core::ink_lines_color_names,
              core::ink_lines_color_labels},
    FxSetting{T::ink_lines, "ink_lines.color", "Line Color", "Color"},
    when(ink_percent("ink_lines.darken", "Darken", "Color"), kInkDarkened),
    FxSetting{T::ink_lines, "ink_lines.lines_only", "Lines Only", "Color"},

    // Deflicker
    deflicker("deflicker.strength", "Strength", "Deflicker"),
    deflicker("deflicker.window", "Window", "Deflicker", 1, {}, .1),
    deflicker("deflicker.lighting", "Lighting", "Lighting"),
    deflicker("deflicker.color", "Color Flicker", "Lighting"),
    deflicker("deflicker.region", "Region Size", "Lighting", 1, {}),
    deflicker("deflicker.tolerance", "Change Tolerance", "Lighting"),
    deflicker("deflicker.detail", "Detail", "Detail"),
    FxSetting{T::deflicker, "deflicker.motion", "Motion From", "Detail", core::deflicker_motion_names,
              core::deflicker_motion_labels},

    // Depth of Field: the inspector's one page, grouped as its lens, iris and breathing rows.
    node_graph_fx_source(T::focus_blur, "focus_blur.depth_source", "Depth Image", "Depth of Field",
                         &core::EffectProperties::focus_blur_source, "Auto"),
    FxSetting{T::focus_blur, "focus_blur.depth_unit", "Depth Unit", "Depth of Field",
              core::focus_blur_depth_unit_names, core::focus_blur_depth_unit_labels},
    lens("focus_blur.focus_distance", "Focus Distance", "Depth of Field", 1, {}, 1, 2),
    lens("focus_blur.f_stop", "F-Stop", "Depth of Field", 1, {}, .1, 1),
    lens("focus_blur.focal_length", "Focal Length", "Depth of Field", 1, " mm", 1, 1),
    lens("focus_blur.sensor_width", "Sensor Width", "Depth of Field", 1, " mm", .1, 1),
    lens("focus_blur.blur_scale", "Blur Scale", "Depth of Field", 100, " %", 1, 0),
    lens("focus_blur.maximum_blur", "Maximum Blur", "Depth of Field", 1, {}, 1, 0),
    node_graph_fx_source(T::focus_blur, "focus_blur.aperture_source", "Aperture", "Iris", &core::EffectProperties::lens_source,
                         "Iris"),
    when(lens("focus_blur.blades", "Blades", "Iris", 1, {}, 1, 0), kFocusIris),
    when(lens("focus_blur.blade_curvature", "Curvature", "Iris", 100, " %", 1, 0), kFocusIris),
    lens("focus_blur.rotation", "Rotation", "Iris", 1, "°", 1, 1),
    lens("focus_blur.aspect", "Aspect", "Iris", 1, {}, .01, 2),
    lens("focus_blur.breathing", "Breathing", "Breathing", 100, " %", 1, 0),
    lens("focus_blur.reference_distance", "Reference Distance", "Breathing", 1, {}, 1, 2),
    FxSetting{T::focus_blur, "focus_blur.breathing_edge", "Edges", "Breathing",
              core::focus_blur_breathing_edge_names, core::focus_blur_breathing_edge_labels},
    FxSetting{T::focus_blur, "focus_blur.view", "View", "View", core::focus_blur_view_names,
              core::focus_blur_view_labels},
};

template <class E>
constexpr std::span<const std::string_view> display_names() {
  return core::display_names<E>;
}
template <class E>
constexpr std::span<const std::string_view> display_labels() {
  return core::display_labels<E>;
}

// Display's rows, from its parameter table in its sections. Pattern Space opens the first
// section; Image Sampling leads Cells and Layout leads Subpixels, as in the inspector.
void append_display(std::vector<NodeGraphFxSetting>& result) {
  std::string_view section;
  for (const auto& spec : core::kDisplayParameters) {
    if (section != spec.section) {
      section = spec.section;
      const auto choice = [&](std::string_view field, std::string_view label, auto names, auto labels) {
        result.push_back({T::display, field, label, section, names, labels});
      };
      if (section == "Scanlines")
        choice("display.space", "Pattern Space", display_names<core::DisplaySpace>(),
               display_labels<core::DisplaySpace>());
      if (section == "Cells")
        choice("display.sampling", "Sampling", display_names<core::DisplaySampling>(),
               display_labels<core::DisplaySampling>());
      if (section == "Subpixels")
        choice("display.layout", "Layout", display_names<core::DisplayLayout>(),
               display_labels<core::DisplayLayout>());
    }
    const bool percent = spec.display_scale == 100;
    const bool fine = spec.property == "display.aspect" || spec.property == "display.phase";
    result.push_back({T::display, spec.property, spec.label, section, kNone, kNone, spec.display_scale,
                      percent ? std::string_view{" %"} : std::string_view{}, fine ? .01 : 1});
  }
  result.push_back({T::display, "display.seed", "Seed", section, kNone, kNone, 1, {}, 1, 0});
}
}  // namespace

std::span<const NodeGraphFxSetting> node_graph_fx_media_settings() {
  // Built on first use from core's constant tables.
  static const auto settings = [] {
    std::vector<NodeGraphFxSetting> result(kSettings.begin(), kSettings.end());
    append_display(result);
    return result;
  }();
  return settings;
}
}  // namespace vecto::ui::windows
