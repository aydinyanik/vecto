#include "node_graph_fx_stylize_row_table.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/crosshatch.hpp"
#include "vecto/core/databend.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/halftone_fx.hpp"
#include "vecto/core/kaleidoscope.hpp"
#include "vecto/core/pixel_sort.hpp"
#include "vecto/core/slice.hpp"

#include <array>
#include <span>
#include <string_view>

namespace vecto::ui::windows {
namespace {
using T = core::EffectType;
using FxSetting = NodeGraphFxSetting;
using Shown = NodeGraphFxShown;
constexpr auto& kNone = kNodeGraphFxNone;

constexpr FxSetting when(FxSetting setting, Shown shown) {
  return node_graph_fx_when(setting, shown);
}

// Mode rows, as each FX's inspector shows them.
constexpr auto kCrosshatchCustomInk = [](const core::EffectEntry& effect, std::string_view) {
  return effect.crosshatch.mode == core::CrosshatchMode::hatch && effect.crosshatch.ink_color == core::CrosshatchInk::custom;
};
constexpr auto kCrosshatchHatch = [](const core::EffectEntry& effect, std::string_view) {
  return effect.crosshatch.mode == core::CrosshatchMode::hatch;
};
constexpr auto kCrosshatchPaint = [](const core::EffectEntry& effect, std::string_view) {
  return effect.crosshatch.mode == core::CrosshatchMode::paint;
};
constexpr auto kHalftoneApplies = [](const core::EffectEntry& effect, std::string_view field) {
  return core::halftone_fx_parameter_applies(effect.halftone, field);
};
constexpr auto kEchoByTime = [](const core::EffectEntry& effect, std::string_view) {
  return !effect.echo_distance_mode;
};
constexpr auto kEchoByDistance = [](const core::EffectEntry& effect, std::string_view) {
  return effect.echo_distance_mode;
};
// The inspector disables Shutter Angle without Override (showing the artboard's); a card hides it.
constexpr auto kMotionBlurOverride = [](const core::EffectEntry& effect, std::string_view) {
  return effect.motion_blur_override;
};
constexpr auto kSliceGrid = [](const core::EffectEntry& effect, std::string_view) {
  return effect.slice.mode == core::SliceMode::grid;
};
constexpr auto kSliceVoronoi = [](const core::EffectEntry& effect, std::string_view) {
  return effect.slice.mode == core::SliceMode::voronoi;
};
constexpr auto kSliceCustom = [](const core::EffectEntry& effect, std::string_view) {
  return effect.slice.mode == core::SliceMode::custom;
};
constexpr auto kSliceLayout = [](const core::EffectEntry& effect, std::string_view) {
  return effect.slice.mode != core::SliceMode::custom;
};
constexpr auto kSliceUnlinked = [](const core::EffectEntry& effect, std::string_view) {
  return !effect.slice.uniform_scale;
};
constexpr auto kKaleidoscopeAxes = [](const core::EffectEntry& effect, std::string_view) {
  return core::kaleidoscope_uses_axes(effect.kaleidoscope.pattern);
};
constexpr auto kKaleidoscopeSize = [](const core::EffectEntry& effect, std::string_view) {
  return core::kaleidoscope_uses_size(effect.kaleidoscope.pattern);
};
constexpr auto kDatabendBits = [](const core::EffectEntry& effect, std::string_view) {
  return effect.databend.mode == core::DatabendMode::bit_damage;
};
constexpr auto kDatabendSlip = [](const core::EffectEntry& effect, std::string_view) {
  return effect.databend.mode == core::DatabendMode::buffer_slip;
};
constexpr bool pixel_sort_uses(const core::PixelSortSettings& s, core::PixelSortMetric metric) {
  return s.metric == metric || s.threshold_metric == metric;
}
constexpr auto kPixelSortHue = [](const core::EffectEntry& effect, std::string_view) {
  return pixel_sort_uses(effect.pixel_sort, core::PixelSortMetric::hue);
};
constexpr auto kPixelSortDetail = [](const core::EffectEntry& effect, std::string_view) {
  return pixel_sort_uses(effect.pixel_sort, core::PixelSortMetric::detail);
};
constexpr auto kPixelSortPolar = [](const core::EffectEntry& effect, std::string_view) {
  return effect.pixel_sort.pattern != core::PixelSortPattern::linear;
};
// Seed acts while something random varies the intervals (a value or a Field on it).
bool pixel_sort_random(const core::EffectEntry& effect, std::string_view) {
  const auto& s = effect.pixel_sort;
  if (s.length_variation > 0 || s.stagger > 0 || s.restart > 0 || s.output == core::PixelSortOutput::intervals)
    return true;
  for (const auto target : {"pixel_sort.length_variation", "pixel_sort.stagger", "pixel_sort.restart"})
    if (!core::field_layers_for_target(effect.fields, target).empty()) return true;
  return false;
}

constexpr std::array<std::string_view, 3> kEchoContentNames{"fill_only", "stroke_only", "fill_and_stroke"};
constexpr std::array<std::string_view, 3> kEchoContentLabels{"Fill only", "Stroke only", "Fill and Stroke"};
constexpr std::array<std::string_view, 2> kMotionModeNames{"object_motion", "deformation"};
constexpr std::array<std::string_view, 2> kMotionModeLabels{"Object motion", "Object + deformation"};
constexpr std::array<std::string_view, 2> kMotionRenderingNames{"anchored", "physical_shutter"};
constexpr std::array<std::string_view, 2> kMotionRenderingLabels{"Anchored", "Physical shutter"};
constexpr std::array<std::string_view, 3> kSliceModeLabels{"Grid", "Voronoi", "Custom Curves"};
constexpr std::array<std::string_view, 5> kSliceEdgeLabels{"Mirror", "Repeat", "Clamp", "Transparent",
                                                           "Free Pieces (Unclipped)"};
constexpr std::array<std::string_view, 2> kMirroringLabels{"Mirror", "Repeat"};
constexpr std::array<std::string_view, 4> kKaleidoscopeEdgeLabels{"Mirror", "Repeat", "Clamp", "Transparent"};
constexpr std::array<std::string_view, 2> kDatabendModeLabels{"Buffer Slip", "Bit Damage"};
constexpr std::array<std::string_view, 2> kDatabendBitLabels{"Flip", "Clear"};
constexpr std::array<std::string_view, 3> kPixelSortPatternLabels{"Linear", "Radial", "Circular"};
constexpr std::array<std::string_view, 9> kPixelSortMetricLabels{
    "Luminosity", "Hue", "Saturation", "Detail Frequency", "Brightness", "Red", "Green", "Blue", "Alpha"};
constexpr std::array<std::string_view, 3> kPixelSortDirectionLabels{"Ascending", "Descending", "Alternating"};
constexpr std::array<std::string_view, 4> kPixelSortOutputLabels{"Result", "Sort Values", "Threshold Mask", "Intervals"};

// The FX's marks: the shapes of kHalftoneShapes without Custom (a one-entry Shape Set).
constexpr std::array<std::string_view, 7> kHalftoneShapeNames{
    "circle", "triangle", "square", "diamond", "hexagon", "characters", "shape_set"};
constexpr std::array<std::string_view, 7> kHalftoneShapeLabels{
    "Circle", "Triangle", "Square", "Diamond", "Hexagon", "Characters", "Shape Set"};
constexpr std::array<std::string_view, 7> kHalftoneChannelLabels{
    "Luminosity", "Hue", "Saturation", "Red", "Green", "Blue", "Alpha"};

template <class E>
constexpr std::span<const std::string_view> halftone_names() {
  return core::halftone_mark_names<E>;
}
template <class E>
constexpr std::span<const std::string_view> halftone_labels() {
  return core::halftone_mark_labels<E>;
}

template <class E>
constexpr std::span<const std::string_view> crosshatch_names() {
  return core::crosshatch_names<E>;
}
template <class E>
constexpr std::span<const std::string_view> crosshatch_labels() {
  return core::crosshatch_labels<E>;
}

// Card order follows each inspector; the first section is its page title. Labels too long
// beside a value are shortened, and "/" in a section name reads "and" (it would nest).
// Motion Blur's one-choice Motion mode, Slice's custom curve source and Echo's profiles stay in
// Attributes.
constexpr std::array kSettings{
    // Crosshatch
    FxSetting{T::crosshatch, "crosshatch.mode", "Mode", "Strokes",
              crosshatch_names<core::CrosshatchMode>(), crosshatch_labels<core::CrosshatchMode>()},
    FxSetting{T::crosshatch, "crosshatch.strokes_only", "Strokes Only", "Strokes"},
    FxSetting{T::crosshatch, "crosshatch.length", "Stroke Length", "Strokes", kNone, kNone, 1, {}, 1, 1},
    when({T::crosshatch, "crosshatch.width", "Pen Width", "Strokes", kNone, kNone, 1, {}, 1, 1}, kCrosshatchHatch),
    when({T::crosshatch, "crosshatch.spacing", "Spacing", "Strokes", kNone, kNone, 1, {}, 1, 1}, kCrosshatchHatch),
    when({T::crosshatch, "crosshatch.brush_width", "Brush Width", "Strokes", kNone, kNone, 1, {}, 1, 1}, kCrosshatchPaint),
    when({T::crosshatch, "crosshatch.detail", "Detail", "Strokes", kNone, kNone, 100, " %", 1, 1}, kCrosshatchPaint),
    FxSetting{T::crosshatch, "crosshatch.overlap", "Stroke Overlap", "Strokes", kNone, kNone, 100, " %", 1, 1},
    when({T::crosshatch, "crosshatch.clustering", "Clustering", "Strokes", kNone, kNone, 100, " %", 1, 1}, kCrosshatchHatch),
    FxSetting{T::crosshatch, "crosshatch.irregularity", "Irregularity", "Strokes", kNone, kNone, 100, " %", 1, 1},
    when({T::crosshatch, "crosshatch.texture", "Brush Texture", "Strokes",
          crosshatch_names<core::CrosshatchBrushTexture>(), crosshatch_labels<core::CrosshatchBrushTexture>()},
         kCrosshatchPaint),
    when({T::crosshatch, "crosshatch.texture_strength", "Texture Strength", "Strokes", kNone, kNone, 100, " %", 1, 1},
         kCrosshatchPaint),
    when({T::crosshatch, "crosshatch.tone_source", "Tone Source", "Ink & Shading",
          crosshatch_names<core::CrosshatchTone>(), crosshatch_labels<core::CrosshatchTone>()}, kCrosshatchHatch),
    when({T::crosshatch, "crosshatch.tone_invert", "Invert Tone", "Ink & Shading"}, kCrosshatchHatch),
    when({T::crosshatch, "crosshatch.ink_color", "Ink Color", "Ink & Shading",
          crosshatch_names<core::CrosshatchInk>(), crosshatch_labels<core::CrosshatchInk>()}, kCrosshatchHatch),
    when({T::crosshatch, "crosshatch.ink_custom", "Custom Ink", "Ink & Shading"}, kCrosshatchCustomInk),
    FxSetting{T::crosshatch, "crosshatch.color_averaging", "Color Averaging", "Ink & Shading", kNone, kNone, 1, {}, 1,
              1},
    FxSetting{T::crosshatch, "crosshatch.direction_source", "Direction Source", "Flow & Motion",
              crosshatch_names<core::CrosshatchDirection>(), crosshatch_labels<core::CrosshatchDirection>()},
    FxSetting{T::crosshatch, "crosshatch.direction_invert", "Invert Direction", "Flow & Motion"},
    FxSetting{T::crosshatch, "crosshatch.angle", "Angle", "Flow & Motion", kNone, kNone, 1, {}, 1, 1},
    FxSetting{T::crosshatch, "crosshatch.scale", "Flow Scale", "Flow & Motion", kNone, kNone, 1, {}, 1, 1},
    FxSetting{T::crosshatch, "crosshatch.following", "Form Following", "Flow & Motion", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::crosshatch, "crosshatch.anchoring", "Motion Anchoring", "Flow & Motion",
              crosshatch_names<core::CrosshatchAnchoring>(), crosshatch_labels<core::CrosshatchAnchoring>()},
    // Halftone. Character Set, Font Family/Style and the Shape Set list stay in Attributes.
    FxSetting{T::halftone, "halftone.shape", "Mark Shape", "Marks", kHalftoneShapeNames, kHalftoneShapeLabels},
    FxSetting{T::halftone, "halftone.channel", "Channel", "Marks", core::kHalftoneChannels, kHalftoneChannelLabels},
    FxSetting{T::halftone, "halftone.invert", "Invert Tone", "Marks"},
    FxSetting{T::halftone, "halftone.grid", "Grid", "Marks", halftone_names<core::HalftoneGrid>(),
              halftone_labels<core::HalftoneGrid>()},
    FxSetting{T::halftone, "halftone.spacing", "Spacing", "Marks"},
    FxSetting{T::halftone, "halftone.angle", "Screen Angle", "Marks", kNone, kNone, 1, "°", 1, 1},
    FxSetting{T::halftone, "halftone.size", "Mark Size", "Marks", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::halftone, "halftone.rotation", "Mark Rotation", "Marks", kNone, kNone, 1, "°", 1, 1},
    FxSetting{T::halftone, "halftone.jitter", "Jitter", "Marks", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::halftone, "halftone.reveal", "Reveal", "Marks", kNone, kNone, 100, " %", 1, 1},
    when({T::halftone, "halftone.order", "Order", "Glyphs", halftone_names<core::HalftoneGlyphOrder>(),
          halftone_labels<core::HalftoneGlyphOrder>()}, kHalftoneApplies),
    when({T::halftone, "halftone.fit", "Fit", "Glyphs", halftone_names<core::HalftoneGlyphFit>(),
          halftone_labels<core::HalftoneGlyphFit>()}, kHalftoneApplies),
    when({T::halftone, "halftone.cycle", "Cycle", "Glyphs", kNone, kNone, 100, " %", 1, 1}, kHalftoneApplies),
    when({T::halftone, "halftone.cycle_rate", "Cycle Rate", "Glyphs", kNone, kNone, 1, " /s", 1, 1}, kHalftoneApplies),
    when({T::halftone, "halftone.seed", "Seed", "Glyphs"}, kHalftoneApplies),
    FxSetting{T::halftone, "halftone.preserve_colors", "Preserve Sampled Colors", "Color"},
    when({T::halftone, "halftone.ink", "Ink Color", "Color"}, kHalftoneApplies),
    // Echo
    FxSetting{T::echo, "echo_content", "Echo Content", "Echo", kEchoContentNames, kEchoContentLabels},
    FxSetting{T::echo, "echo_distance_mode", "Echo by Distance", "Echo"},
    when({T::echo, "echo_interval", "Interval (frames)", "Echo", kNone, kNone, 1, {}, .1}, kEchoByTime),
    when({T::echo, "echo_copies", "Copies", "Echo"}, kEchoByTime),
    when({T::echo, "echo_spacing", "Spacing (px)", "Echo"}, kEchoByDistance),
    when({T::echo, "echo_max_distance", "Max Distance (px)", "Echo"}, kEchoByDistance),
    FxSetting{T::echo, "echo_on_top", "New Copies on Top", "Echo"},
    // Motion Blur
    FxSetting{T::motion_blur, "motion_blur_mode", "Motion", "Motion", kMotionModeNames, kMotionModeLabels},
    FxSetting{T::motion_blur, "motion_blur_rendering", "Rendering", "Motion", kMotionRenderingNames,
              kMotionRenderingLabels},
    FxSetting{T::motion_blur, "motion_blur_override", "Override Shutter", "Motion"},
    when({T::motion_blur, "motion_blur_shutter", "Shutter Angle", "Shutter", kNone, kNone, 1, "°"}, kMotionBlurOverride),
    FxSetting{T::motion_blur, "motion_blur_samples", "Samples", "Shutter"},
    FxSetting{T::motion_blur, "motion_blur_alignment", "Alignment", "Shutter", kNone, kNone, 100, " %"},
    // Slice
    FxSetting{T::slice, "slice.strength", "Strength", "Slices", kNone, kNone, 100, " %"},
    FxSetting{T::slice, "slice.mode", "Source", "Slices", core::slice_enum_names<core::SliceMode>, kSliceModeLabels},
    when({T::slice, "slice.columns", "Columns", "Slices"}, kSliceGrid),
    when({T::slice, "slice.rows", "Rows", "Slices"}, kSliceGrid),
    when({T::slice, "slice.column_variation", "Width random", "Slices", kNone, kNone, 100, " %"}, kSliceGrid),
    when({T::slice, "slice.row_variation", "Height random", "Slices", kNone, kNone, 100, " %"}, kSliceGrid),
    when({T::slice, "slice.shuffle", "Shuffle tiles", "Slices"}, kSliceGrid),
    when({T::slice, "slice.count", "Count", "Slices"}, kSliceVoronoi),
    when({T::slice, "slice.layout_seed", "Layout seed", "Slices"}, kSliceLayout),
    when({T::slice, "slice.hide_open_areas", "Hide open areas", "Slices"}, kSliceCustom),
    FxSetting{T::slice, "slice.edge", "Edge handling", "Slices", core::slice_enum_names<core::SliceEdge>,
              kSliceEdgeLabels},
    FxSetting{T::slice, "slice.seed", "Random seed", "Slices"},
    FxSetting{T::slice, "slice.position_x", "Position X", "Content Transform"},
    FxSetting{T::slice, "slice.position_y", "Position Y", "Content Transform"},
    FxSetting{T::slice, "slice.random_position_x", "Position rnd X", "Content Transform"},
    FxSetting{T::slice, "slice.random_position_y", "Position rnd Y", "Content Transform"},
    FxSetting{T::slice, "slice.uniform_scale", "Uniform scale", "Content Transform"},
    FxSetting{T::slice, "slice.scale_x", "Scale X", "Content Transform", kNone, kNone, 100, " %"},
    when({T::slice, "slice.scale_y", "Scale Y", "Content Transform", kNone, kNone, 100, " %"}, kSliceUnlinked),
    FxSetting{T::slice, "slice.random_scale_x", "Scale rnd X", "Content Transform", kNone, kNone, 100, " %"},
    when({T::slice, "slice.random_scale_y", "Scale rnd Y", "Content Transform", kNone, kNone, 100, " %"},
         kSliceUnlinked),
    FxSetting{T::slice, "slice.rotation", "Rotation", "Content Transform"},
    FxSetting{T::slice, "slice.random_rotation", "Rotation rnd", "Content Transform"},
    FxSetting{T::slice, "slice.opacity", "Opacity", "Slice Color", kNone, kNone, 100, " %"},
    FxSetting{T::slice, "slice.random_opacity", "Opacity rnd", "Slice Color", kNone, kNone, 100, " %"},
    FxSetting{T::slice, "slice.hue", "Hue", "Slice Color"},
    FxSetting{T::slice, "slice.random_hue", "Hue rnd", "Slice Color"},
    FxSetting{T::slice, "slice.saturation", "Saturation", "Slice Color", kNone, kNone, 100, " %"},
    FxSetting{T::slice, "slice.value", "Value", "Slice Color", kNone, kNone, 100, " %"},
    FxSetting{T::slice, "slice.random_saturation", "Saturation rnd", "Slice Color", kNone, kNone, 100, " %"},
    FxSetting{T::slice, "slice.random_value", "Value rnd", "Slice Color", kNone, kNone, 100, " %"},
    // Kaleidoscope
    FxSetting{T::kaleidoscope, "kaleidoscope.pattern", "Pattern", "Pattern",
              core::kaleidoscope_enum_names<core::KaleidoscopePattern>, core::kaleidoscope_pattern_labels},
    FxSetting{T::kaleidoscope, "kaleidoscope.mirroring", "Mirroring", "Pattern",
              core::kaleidoscope_enum_names<core::KaleidoscopeMirroring>, kMirroringLabels},
    when({T::kaleidoscope, "kaleidoscope.axes", "Axes", "Pattern"}, kKaleidoscopeAxes),
    FxSetting{T::kaleidoscope, "kaleidoscope.angle", "Axis Angle", "Pattern"},
    when({T::kaleidoscope, "kaleidoscope.pattern_size", "Pattern Size", "Pattern", kNone, kNone, 1, {}, 1, 3},
         kKaleidoscopeSize),
    FxSetting{T::kaleidoscope, "kaleidoscope.center_x", "Center X", "Pattern"},
    FxSetting{T::kaleidoscope, "kaleidoscope.center_y", "Center Y", "Pattern"},
    FxSetting{T::kaleidoscope, "kaleidoscope.source_x", "Source Offset X", "Source"},
    FxSetting{T::kaleidoscope, "kaleidoscope.source_y", "Source Offset Y", "Source"},
    FxSetting{T::kaleidoscope, "kaleidoscope.source_rotation", "Source Rotation", "Source"},
    FxSetting{T::kaleidoscope, "kaleidoscope.source_scale", "Source Zoom", "Source", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::kaleidoscope, "kaleidoscope.edge", "Edge Sampling", "Source",
              core::kaleidoscope_enum_names<core::KaleidoscopeEdge>, kKaleidoscopeEdgeLabels},
    // Fragment Shift
    FxSetting{T::fragment_shift, "fragment_shift.mode", "Fragment Mode", "Fragments", core::fragment_shift_mode_names,
              core::fragment_shift_mode_labels},
    FxSetting{T::fragment_shift, "fragment_shift.breakup", "Breakup", "Fragments", kNone, kNone, 100, " %"},
    FxSetting{T::fragment_shift, "fragment_shift.scale", "Fragment Size", "Fragments", kNone, kNone, 100, " %"},
    FxSetting{T::fragment_shift, "fragment_shift.reveal", "Reveal", "Fragments", kNone, kNone, 100, " %"},
    FxSetting{T::fragment_shift, "fragment_shift.displacement", "Displacement", "Fragments", kNone, kNone, 100, " %"},
    FxSetting{T::fragment_shift, "fragment_shift.grouping", "Grouping", "Fragments", kNone, kNone, 100, " %"},
    FxSetting{T::fragment_shift, "fragment_shift.detail_preservation", "Detail", "Preservation", kNone, kNone, 100,
              " %"},
    FxSetting{T::fragment_shift, "fragment_shift.structure_preservation", "Structure", "Preservation", kNone, kNone,
              100, " %"},
    FxSetting{T::fragment_shift, "fragment_shift.directional", "Directional", "Direction and Randomness"},
    FxSetting{T::fragment_shift, "fragment_shift.direction", "Direction", "Direction and Randomness"},
    FxSetting{T::fragment_shift, "fragment_shift.randomness", "Randomness", "Direction and Randomness", kNone, kNone,
              100, " %"},
    FxSetting{T::fragment_shift, "fragment_shift.seed", "Seed", "Direction and Randomness"},
    FxSetting{T::fragment_shift, "fragment_shift.evolution", "Evolution", "Direction and Randomness", kNone, kNone, 1,
              {}, .05, 3},
    // Databend
    FxSetting{T::databend, "databend.mode", "Mode", "Damage", core::databend_enum_names<core::DatabendMode>,
              kDatabendModeLabels},
    FxSetting{T::databend, "databend.density", "Damage Density", "Damage", kNone, kNone, 100, " %"},
    FxSetting{T::databend, "databend.cell_size", "Data Cell Size", "Damage"},
    FxSetting{T::databend, "databend.chunk_size", "Chunk Size", "Damage"},
    FxSetting{T::databend, "databend.preserve_alpha", "Preserve Alpha", "Damage"},
    when({T::databend, "databend.bit_operation", "Bit Operation", "Byte and Bit Operation",
          core::databend_enum_names<core::DatabendBitOperation>, kDatabendBitLabels},
         kDatabendBits),
    when({T::databend, "databend.read_offset", "Byte Offset", "Byte and Bit Operation"}, kDatabendSlip),
    when({T::databend, "databend.row_stride", "Row Stride", "Byte and Bit Operation"}, kDatabendSlip),
    when({T::databend, "databend.channel_offset", "Channel Offset", "Byte and Bit Operation"}, kDatabendSlip),
    when({T::databend, "databend.bit_mask", "Bit Mask", "Byte and Bit Operation"}, kDatabendBits),
    FxSetting{T::databend, "databend.seed", "Seed", "Randomness"},
    FxSetting{T::databend, "databend.evolution", "Evolution", "Randomness", kNone, kNone, 1, {}, .1},
    // Pixel Sort
    FxSetting{T::pixel_sort, "pixel_sort.pattern", "Pattern", "Sort", core::pixel_sort_enum_names<core::PixelSortPattern>,
              kPixelSortPatternLabels},
    FxSetting{T::pixel_sort, "pixel_sort.metric", "Sort By", "Sort", core::pixel_sort_enum_names<core::PixelSortMetric>,
              kPixelSortMetricLabels},
    FxSetting{T::pixel_sort, "pixel_sort.direction", "Direction", "Sort",
              core::pixel_sort_enum_names<core::PixelSortDirection>, kPixelSortDirectionLabels},
    FxSetting{T::pixel_sort, "pixel_sort.strength", "Strength", "Sort", kNone, kNone, 100, " %"},
    FxSetting{T::pixel_sort, "pixel_sort.angle", "Angle", "Sort"},
    FxSetting{T::pixel_sort, "pixel_sort.length", "Length", "Intervals"},
    FxSetting{T::pixel_sort, "pixel_sort.minimum_length", "Minimum Length", "Intervals"},
    FxSetting{T::pixel_sort, "pixel_sort.length_variation", "Length Variation", "Intervals", kNone, kNone, 100, " %"},
    FxSetting{T::pixel_sort, "pixel_sort.offset", "Offset", "Intervals"},
    FxSetting{T::pixel_sort, "pixel_sort.stagger", "Stagger", "Intervals", kNone, kNone, 100, " %"},
    FxSetting{T::pixel_sort, "pixel_sort.restart", "Random Restart", "Intervals", kNone, kNone, 100, " %"},
    FxSetting{T::pixel_sort, "pixel_sort.threshold_metric", "Threshold By", "Threshold & Analysis",
              core::pixel_sort_enum_names<core::PixelSortMetric>, kPixelSortMetricLabels},
    FxSetting{T::pixel_sort, "pixel_sort.invert_threshold", "Invert Threshold", "Threshold & Analysis"},
    FxSetting{T::pixel_sort, "pixel_sort.threshold_low", "Threshold Low", "Threshold & Analysis", kNone, kNone, 100,
              " %"},
    FxSetting{T::pixel_sort, "pixel_sort.threshold_high", "Threshold High", "Threshold & Analysis", kNone, kNone, 100,
              " %"},
    FxSetting{T::pixel_sort, "pixel_sort.threshold_softness", "Threshold Softness", "Threshold & Analysis", kNone,
              kNone, 100, " %"},
    when({T::pixel_sort, "pixel_sort.hue_offset", "Hue Origin", "Threshold & Analysis"}, kPixelSortHue),
    when({T::pixel_sort, "pixel_sort.detail_radius", "Detail Radius", "Threshold & Analysis"}, kPixelSortDetail),
    when({T::pixel_sort, "pixel_sort.detail_gain", "Detail Gain", "Threshold & Analysis"}, kPixelSortDetail),
    when({T::pixel_sort, "pixel_sort.angular_span", "Angular Span", "Polar Pattern"}, kPixelSortPolar),
    when({T::pixel_sort, "pixel_sort.inner_radius", "Inner Radius", "Polar Pattern"}, kPixelSortPolar),
    when({T::pixel_sort, "pixel_sort.center_x", "Center X", "Polar Pattern", kNone, kNone, 100, " %"}, kPixelSortPolar),
    when({T::pixel_sort, "pixel_sort.center_y", "Center Y", "Polar Pattern", kNone, kNone, 100, " %"}, kPixelSortPolar),
    FxSetting{T::pixel_sort, "pixel_sort.output", "Preview", "Sampling & Preview",
              core::pixel_sort_enum_names<core::PixelSortOutput>, kPixelSortOutputLabels},
    FxSetting{T::pixel_sort, "pixel_sort.band_width", "Band Width", "Sampling & Preview"},
    FxSetting{T::pixel_sort, "pixel_sort.sample_size", "Sample Size", "Sampling & Preview"},
    when({T::pixel_sort, "pixel_sort.seed", "Seed", "Sampling & Preview"}, pixel_sort_random),
    // Datamosh
    FxSetting{T::datamosh, "datamosh.block_size", "Block Size", "Temporal Damage", kNone, kNone, 1, {}, 1, 1},
    FxSetting{T::datamosh, "datamosh.motion_strength", "Motion Strength", "Temporal Damage", kNone, kNone, 100, " %", 1,
              1},
    FxSetting{T::datamosh, "datamosh.persistence", "Persistence", "Temporal Damage", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::datamosh, "datamosh.refresh_amount", "Refresh Amount", "Temporal Damage", kNone, kNone, 100, " %", 1,
              1},
    FxSetting{T::datamosh, "datamosh.corruption", "Corruption", "Temporal Damage", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::datamosh, "datamosh.mixed_blocks", "Mixed Blocks", "Temporal Damage", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::datamosh, "datamosh.gravity_speed", "Gravity Speed", "Drift", kNone, kNone, 1, " u/s", 1, 1},
    FxSetting{T::datamosh, "datamosh.gravity_direction", "Gravity Direction", "Drift", kNone, kNone, 1, "°", 1, 1},
    FxSetting{T::datamosh, "datamosh.gravity_variation", "Gravity Variation", "Drift", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::datamosh, "datamosh.channel_split", "RGB Split", "Color and Randomness", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::datamosh, "datamosh.hue_shift", "Trail Hue Shift", "Color and Randomness", kNone, kNone, 1, "°/s", 1,
              1},
    FxSetting{T::datamosh, "datamosh.saturation_decay", "Saturation Decay", "Color and Randomness", kNone, kNone, 100,
              " %", 1, 1},
    FxSetting{T::datamosh, "datamosh.quantization", "Trail Quantization", "Color and Randomness", kNone, kNone, 100,
              " %", 1, 1},
    FxSetting{T::datamosh, "datamosh.seed", "Seed", "Color and Randomness"},
    // Ink Bleed
    FxSetting{T::ink_bleed, "ink_bleed.spread", "Spread", "Bleed", kNone, kNone, 1, " u/s", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.reach", "Reach", "Bleed", kNone, kNone, 1, " u", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.density", "Density", "Bleed", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.dilution", "Dilution", "Bleed", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.decay", "Decay", "Bleed", kNone, kNone, 1, {}, .1},
    FxSetting{T::ink_bleed, "ink_bleed.feathering", "Feathering", "Bleed", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.blend", "Blend", "Bleed", kNone, kNone, 1, " u", .5, 1},
    FxSetting{T::ink_bleed, "ink_bleed.paper_scale", "Paper Scale", "Paper and Flow", kNone, kNone, 1, " u", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.paper_grain", "Paper Grain", "Paper and Flow", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.flow", "Flow", "Paper and Flow", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.flow_scale", "Flow Scale", "Paper and Flow", kNone, kNone, 1, " u", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.diffusion", "Diffusion", "Paper and Flow", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.edge_darkening", "Edge Darkening", "Edge and Color", kNone, kNone, 100, " %", 1,
              1},
    FxSetting{T::ink_bleed, "ink_bleed.edge_width", "Edge Width", "Edge and Color", kNone, kNone, 1, " u", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.hue_shift", "Hue Shift", "Edge and Color", kNone, kNone, 1, "°", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.gravity", "Gravity", "Direction and Randomness", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.gravity_direction", "Gravity Direction", "Direction and Randomness", kNone,
              kNone, 1, "°", 1, 1},
    FxSetting{T::ink_bleed, "ink_bleed.seed", "Seed", "Direction and Randomness"},
};
}  // namespace

std::span<const NodeGraphFxSetting> node_graph_fx_stylize_settings() {
  return kSettings;
}
}  // namespace vecto::ui::windows
