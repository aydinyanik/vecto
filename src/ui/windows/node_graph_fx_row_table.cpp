#include "node_graph_fx_row_table.hpp"

#include "node_graph_fx_color_row_table.hpp"
#include "node_graph_fx_generate_row_table.hpp"
#include "node_graph_fx_map_row_table.hpp"
#include "node_graph_fx_media_row_table.hpp"
#include "node_graph_fx_stylize_row_table.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/chromatic_aberration.hpp"
#include "vecto/core/invert_colors.hpp"
#include "vecto/core/kuwahara.hpp"
#include "vecto/core/lens_flare.hpp"
#include "vecto/core/lens_distortion.hpp"
#include "vecto/core/merge_effect.hpp"
#include "vecto/core/morphology.hpp"
#include "vecto/core/mosaic.hpp"
#include "vecto/core/object_image_effect.hpp"
#include "vecto/core/combine_channels_effect.hpp"
#include "vecto/core/organic_flow.hpp"
#include "vecto/core/posterize.hpp"
#include "vecto/core/raster_transform.hpp"
#include "vecto/core/repeat_intent.hpp"
#include "vecto/core/sharpen.hpp"
#include "vecto/core/stroke_fx.hpp"
#include "vecto/core/threshold.hpp"
#include "vecto/core/transition.hpp"
#include "vecto/core/vignette_effect.hpp"
#include "vecto/core/nan_cleanup_effect.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

namespace vecto::ui::windows {
namespace {
using T = core::EffectType;
using FxSetting = NodeGraphFxSetting;
using Shown = NodeGraphFxShown;
constexpr auto& kNone = kNodeGraphFxNone;
constexpr auto& kNoiseBlock = kNodeGraphFxNoiseBlock;

constexpr FxSetting when(FxSetting setting, Shown shown) {
  return node_graph_fx_when(setting, shown);
}

constexpr auto kInvertTogether = [](const core::EffectEntry& effect, std::string_view) {
  return effect.invert_colors.channels == core::InvertColorsChannels::together;
};
constexpr auto kInvertPerChannel = [](const core::EffectEntry& effect, std::string_view) {
  return effect.invert_colors.channels == core::InvertColorsChannels::per_channel;
};
constexpr auto kPosterizeTogether = [](const core::EffectEntry& effect, std::string_view) {
  return effect.posterize.channels == core::PosterizeChannels::together;
};
constexpr auto kPosterizePerChannel = [](const core::EffectEntry& effect, std::string_view) {
  return effect.posterize.channels == core::PosterizeChannels::per_channel;
};

// Mode rows of the kinds below, as each FX's inspector shows them.
constexpr auto kSharpenShown = [](const core::EffectEntry& effect, std::string_view field) {
  return core::sharpen_parameter_applies(effect.sharpen, field);
};
constexpr auto kKuwaharaShown = [](const core::EffectEntry& effect, std::string_view field) {
  return core::kuwahara_parameter_applies(effect.kuwahara.mode, field);
};
constexpr auto kMosaicShown = [](const core::EffectEntry& effect, std::string_view field) {
  return core::mosaic_parameter_applies(effect.mosaic, field);
};
constexpr bool threshold_rgb(const core::ThresholdSettings& settings) {
  return settings.input == core::ThresholdInput::rgb || settings.input == core::ThresholdInput::luminance_rgb;
}
constexpr auto kThresholdRange = [](const core::EffectEntry& effect, std::string_view) {
  return effect.threshold.mode == core::ThresholdMode::inside || effect.threshold.mode == core::ThresholdMode::outside;
};
constexpr auto kThresholdRgb = [](const core::EffectEntry& effect, std::string_view) {
  return threshold_rgb(effect.threshold);
};
constexpr auto kThresholdScalar = [](const core::EffectEntry& effect, std::string_view) {
  return !threshold_rgb(effect.threshold);
};
constexpr auto kThresholdColors = [](const core::EffectEntry& effect, std::string_view) {
  return !threshold_rgb(effect.threshold) && effect.threshold.output == core::ThresholdOutput::colors;
};
// Hue/Saturation/Luminance swaps Hue and Saturation for the Colorize pair, like its inspector.
constexpr auto kColorizeOff = [](const core::EffectEntry& effect, std::string_view) {
  return !effect.colorize;
};
constexpr auto kColorizeOn = [](const core::EffectEntry& effect, std::string_view) {
  return effect.colorize;
};
// Stroke's gradient and pattern rows follow its Fill Type; Shape Burst ignores Angle and Scale.
constexpr auto kStrokeShown = [](const core::EffectEntry& effect, std::string_view field) {
  return core::stroke_fx_parameter_applies(effect.stroke, field);
};
constexpr auto kStrokeGradient = [](const core::EffectEntry& effect, std::string_view) {
  return effect.stroke.fill == core::StrokeFxFill::gradient;
};
constexpr auto kStrokeAcross = [](const core::EffectEntry& effect, std::string_view) {
  return effect.stroke.fill == core::StrokeFxFill::gradient &&
      effect.stroke.gradient_style != core::StrokeFxGradientStyle::shape_burst;
};
constexpr auto kStrokeColor = [](const core::EffectEntry& effect, std::string_view) {
  return effect.stroke.fill == core::StrokeFxFill::color;
};
// Lens Distortion's Projection and Field of View act on the Fisheye model only.
constexpr auto kLensFisheye = [](const core::EffectEntry& effect, std::string_view) {
  return effect.lens_distortion.model == core::LensModel::fisheye;
};
// Transform: Scale Y follows Scale X while Link Scale is on; Wrap Pixels overrides Edge Sampling.
constexpr auto kTransformUnlinked = [](const core::EffectEntry& effect, std::string_view) {
  return !effect.transform.uniform_scale;
};
constexpr auto kTransformUnwrapped = [](const core::EffectEntry& effect, std::string_view) {
  return !effect.transform.wrap;
};
// Merge: Operator, Subtractive – Additive and Burn In apply with the Normal Apply Mode only.
constexpr auto kMergeNormal = [](const core::EffectEntry& effect, std::string_view) {
  return effect.blend_mode == core::BlendMode::normal;
};
// Repeat zone: Draw Order and Include Source layer passes, so they apply while Keep is All Passes.
constexpr auto kRepeatKeepsAll = [](const core::EffectEntry& effect, std::string_view) {
  return effect.repeat.output == core::RepeatOutput::all;
};
constexpr FxSetting with_help(FxSetting setting, std::string_view help) {
  setting.help = help;
  return setting;
}
constexpr std::array<std::string_view, 8> kMergeOperatorLabels{"Over", "In", "Held Out", "Atop",
                                                               "XOr", "Under", "Mask", "Stencil"};
constexpr std::array<std::string_view, 2> kRepeatKeepLabels{"All Passes", "Last Only"};
constexpr std::array<std::string_view, 2> kRepeatDrawOrderLabels{"Last Behind", "Last on Top"};
// Film Grain's Color Amount only acts on colored grain.
constexpr auto kGrainColored = [](const core::EffectEntry& effect, std::string_view) {
  return !effect.film_grain_monochromatic;
};
// Lens Flare: Position acts in Point mode, Offset otherwise, the spot values with Bright Spots
// and the dirt values with their Dirt Source (core::lens_flare_property_applies).
// Source rows shown like the Transition inspector's pickers.
constexpr auto kTransitionCurve = [](const core::EffectEntry& effect, std::string_view) {
  return effect.transition.mode == core::TransitionMode::shape && effect.transition.shape == core::TransitionShape::custom;
};
constexpr auto kTransitionImage = [](const core::EffectEntry& effect, std::string_view) {
  return effect.transition.mode == core::TransitionMode::luma && effect.transition.luma == core::TransitionLuma::image;
};
constexpr auto kLensFlareShown = [](const core::EffectEntry& effect, std::string_view field) {
  return core::lens_flare_property_applies(effect.lens_flare, field);
};
// The Lights section acts on a Light Object's members or on Bright Spots, never on one Point.
constexpr auto kLensFlareLights = [](const core::EffectEntry& effect, std::string_view field) {
  return effect.lens_flare.source_mode != core::LensFlareSourceMode::point &&
      core::lens_flare_property_applies(effect.lens_flare, field);
};
// Transition rows follow its Mode (and Shape, Pattern, Luma source), like its inspector. Stroke
// Width shows for every Custom Curve shape: the inspector also checks the curve is open.
bool transition_row_shown(const core::TransitionSettings& s, std::string_view field) {
  using Mode = core::TransitionMode;
  using Pattern = core::TransitionPattern;
  const auto name = field.substr(std::string_view("transition.").size());
  const bool ordered = s.mode == Mode::pattern && (s.pattern == Pattern::mosaic || s.pattern == Pattern::waterfall);
  if (name == "shape" || name == "aspect") return s.mode == Mode::shape;
  if (name == "pattern") return s.mode == Mode::pattern;
  if (name == "luma" || name == "luma_contrast" || name == "luma_bias") return s.mode == Mode::luma;
  if (name == "center_x" || name == "center_y")
    return s.mode == Mode::directional || s.mode == Mode::doors || s.mode == Mode::shape || s.mode == Mode::radial ||
        (s.mode == Mode::luma && s.luma == core::TransitionLuma::radial_gradient);
  if (name == "balance") return s.mode == Mode::doors;
  if (name == "segments") return s.mode == Mode::radial;
  if (name == "points" || name == "inner_radius") return s.mode == Mode::shape && s.shape == core::TransitionShape::star;
  if (name == "stroke_width") return s.mode == Mode::shape && s.shape == core::TransitionShape::custom;
  if (name == "columns") return s.mode == Mode::pattern && s.pattern != Pattern::comb;
  if (name == "rows") return s.mode == Mode::pattern && s.pattern != Pattern::blinds;
  if (name == "order" || name == "random_order" || name == "random_timing" || name == "seed") return ordered;
  if (name == "stagger") return s.mode == Mode::pattern && s.pattern == Pattern::waterfall;
  if (name == "slide_distance") return s.mode == Mode::slide;
  if (name == "map_scale" || name == "map_x" || name == "map_y") return s.mode == Mode::luma || s.mode == Mode::noise;
  return true;
}
constexpr auto kTransitionShown = [](const core::EffectEntry& effect, std::string_view field) {
  return transition_row_shown(effect.transition, field);
};
constexpr auto kTransitionNoise = [](const core::EffectEntry& effect, std::string_view) {
  return effect.transition.mode == core::TransitionMode::noise;
};


constexpr std::array<std::string_view, 2> kRadialBlurModes{"spin", "zoom"};
constexpr std::array<std::string_view, 2> kRadialBlurModeLabels{"Spin", "Zoom"};
constexpr std::array<std::string_view, 2> kInvertChannels{"together", "per_channel"};
constexpr std::array<std::string_view, 2> kObjectImageStageLabels{"Original", "Rendered"};
constexpr std::array<std::string_view, 3> kObjectImageChannelLabels{"RGBA", "Alpha", "Luma"};
constexpr std::array<std::string_view, 3> kChromaticChannelLabels{"Red + Green", "Red + Blue", "Green + Blue"};
constexpr std::array<std::string_view, 2> kSpaceNames{"object", "canvas"};
constexpr std::array<std::string_view, 2> kSpaceLabels{"Object", "Canvas"};
// Bloom's glow colors (Ramp is Light Rays only).
constexpr std::array<std::string_view, 3> kGlowColorModes{"source", "tint", "solid"};
constexpr std::array<std::string_view, 3> kGlowColorModeLabels{"Source", "Tint", "Solid"};
// Exponential Glow names Solid "Two Colors" (its Core and Outer colors); Light Rays adds Ramp.
constexpr std::array<std::string_view, 3> kTwoColorModeLabels{"Source", "Tint", "Two Colors"};
constexpr std::array<std::string_view, 4> kRayColorModes{"source", "tint", "solid", "ramp"};
constexpr std::array<std::string_view, 4> kRayColorModeLabels{"Source", "Tint", "Solid", "Ramp"};

constexpr std::array<std::string_view, 11> kNeighborhoodLabels{
    "Square", "Circle", "Octagon", "Dodecagon", "Diamond", "Hexagon", "Cross", "Diagonal Cross", "Asterisk",
    "Horizontal", "Vertical"};
constexpr std::array<std::string_view, 2> kEdgeQualityLabels{"Crisp", "Smooth"};
constexpr std::array<std::string_view, 2> kLensModelLabels{"Polynomial", "Fisheye"};
constexpr std::array<std::string_view, 2> kLensDirectionLabels{"Distort", "Correct"};
constexpr std::array<std::string_view, 2> kLensProjectionLabels{"Equidistant", "Equisolid"};
constexpr std::array<std::string_view, 2> kLensBoundsLabels{"Expand", "Crop to Input"};
constexpr std::array<std::string_view, 5> kResamplingNames{"nearest", "bilinear", "bicubic", "catmull-rom",
                                                            "lanczos"};
constexpr std::array<std::string_view, 5> kResamplingLabels{"Nearest Neighbor", "Bilinear", "Bicubic (Mitchell)",
                                                             "Catmull-Rom", "Lanczos"};
constexpr std::array<std::string_view, 3> kSlopeBlurModes{"blur", "min", "max"};
constexpr std::array<std::string_view, 3> kSlopeBlurModeLabels{"Blur", "Min (Erode)", "Max (Dilate)"};
constexpr std::array<std::string_view, 4> kEdgeLabels{"Transparent", "Clamp", "Repeat", "Mirror"};
// Organic Flow's Source Channel, in its inspector's order.
constexpr std::array<std::string_view, 8> kOrganicChannels{"luma", "value", "hue", "saturation", "red", "green", "blue",
                                                           "alpha"};
constexpr std::array<std::string_view, 8> kOrganicChannelLabels{
    "Luma / Brightness", "Value", "Hue", "Saturation", "Red", "Green", "Blue", "Alpha"};
// Transition's modes, as its inspector names them.
constexpr std::array<std::string_view, 8> kTransitionModeLabels{
    "Directional", "Doors / Split", "Shape / Iris", "Radial / Clock", "Pattern", "Slide", "Luma", "Noise"};
constexpr std::array<std::string_view, 5> kTransitionShapeLabels{
    "Circle / Iris", "Box / Rectangle", "Diamond", "Star", "Custom Curve"};
constexpr std::array<std::string_view, 5> kTransitionPatternLabels{
    "Venetian Blinds", "Comb / Split", "Checkerboard", "Blocks / Mosaic", "Waterfall / Staggered"};
constexpr std::array<std::string_view, 4> kTransitionLumaLabels{
    "Linear Gradient", "Radial Gradient", "Input Brightness", "Image Map"};
constexpr std::array<std::string_view, 5> kTransitionOrderLabels{
    "Forward", "Backward", "Center Out", "Edges In", "Random"};

// A Lens Flare number row: its label, display scale and suffix come from the FX's own property
// table (core::lens_flare_properties), like its inspector. Seeds, Blades and Max Lights are
// whole numbers.
FxSetting lens_flare_number(std::string_view field, std::string_view section, Shown shown = nullptr) {
  FxSetting setting{T::lens_flare, field, field, section};
  if (const auto* spec = core::find_lens_flare_property(field)) {
    setting.label = spec->label;
    setting.scale = spec->display_scale;
    setting.suffix = spec->suffix;
  }
  const bool whole = field == "lens_flare.dirt_seed" || field == "lens_flare.flicker_seed" ||
      field == "lens_flare.aperture_blades" || field == "lens_flare.max_lights" ||
      field == "lens_flare.variation_seed";
  setting.decimals = whole ? 0 : 2;
  setting.shown = shown;
  return setting;
}

// The public blend modes (no Pass Through), as a split's blend mode button offers them.
std::vector<std::string_view> blend_mode_strings(std::string_view (*text)(core::BlendMode) noexcept) {
  std::vector<std::string_view> result;
  for (const auto mode : core::kBlendModes) result.push_back(text(mode));
  return result;
}
const auto kBlendModeNames = blend_mode_strings(core::blend_mode_name);
const auto kBlendModeLabels = blend_mode_strings(core::blend_mode_display_name);

// Card order follows the inspector's groups. Shared fields (Radius, Opacity) repeat per kind,
// with the same label and display everywhere. Not constexpr: the blend mode lists are built
// from the core blend mode table above.
const std::array kSettings{
    FxSetting{T::gaussian_blur, "blur_radius", "Radius", "Blur"},
    FxSetting{T::lens_blur, "blur_radius", "Radius", "Blur"},
    node_graph_fx_source(T::lens_blur, "lens.source", "Aperture", "Blur", &core::EffectProperties::lens_source, "Circle"),
    FxSetting{T::high_pass, "blur_radius", "Radius", "High Pass"},
    FxSetting{T::directional_blur, "directional_distance", "Distance", "Blur"},
    FxSetting{T::directional_blur, "directional_angle", "Angle", "Blur", kNone, kNone, 1, "°"},
    FxSetting{T::drop_shadow, "shadow_color", "Color", "Shadow"},
    FxSetting{T::drop_shadow, "shadow_opacity", "Opacity", "Shadow", kNone, kNone, 100, " %"},
    FxSetting{T::drop_shadow, "shadow_x", "Offset X", "Shadow"},
    FxSetting{T::drop_shadow, "shadow_y", "Offset Y", "Shadow"},
    FxSetting{T::drop_shadow, "blur_radius", "Radius", "Shadow"},
    FxSetting{T::drop_shadow, "spread_radius", "Spread", "Shadow"},
    FxSetting{T::drop_shadow, "shadow_space", "Space", "Shadow", kSpaceNames, kSpaceLabels},
    // The Switch to Highlight button is in Attributes only.
    FxSetting{T::inner_shadow, "shadow_color", "Color", "Shadow"},
    FxSetting{T::inner_shadow, "shadow_opacity", "Opacity", "Shadow", kNone, kNone, 100, " %"},
    FxSetting{T::inner_shadow, "shadow_x", "Offset X", "Shadow"},
    FxSetting{T::inner_shadow, "shadow_y", "Offset Y", "Shadow"},
    FxSetting{T::inner_shadow, "blur_radius", "Radius", "Shadow"},
    FxSetting{T::inner_shadow, "spread_radius", "Spread", "Shadow"},
    FxSetting{T::inner_shadow, "shadow_space", "Space", "Shadow", kSpaceNames, kSpaceLabels},
    FxSetting{T::outer_glow, "shadow_color", "Color", "Glow"},
    FxSetting{T::outer_glow, "shadow_opacity", "Opacity", "Glow", kNone, kNone, 100, " %"},
    FxSetting{T::outer_glow, "blur_radius", "Radius", "Glow"},
    FxSetting{T::outer_glow, "spread_radius", "Spread", "Glow"},
    FxSetting{T::inner_glow, "shadow_color", "Color", "Glow"},
    FxSetting{T::inner_glow, "shadow_opacity", "Opacity", "Glow", kNone, kNone, 100, " %"},
    FxSetting{T::inner_glow, "blur_radius", "Radius", "Glow"},
    FxSetting{T::inner_glow, "spread_radius", "Spread", "Glow"},
    FxSetting{T::bloom, "blur_radius", "Radius", "Bloom"},
    FxSetting{T::bloom, "light_intensity", "Intensity", "Bloom", kNone, kNone, 100, " %"},
    FxSetting{T::bloom, "light_threshold", "Threshold", "Bloom", kNone, kNone, 1, {}, .01},
    FxSetting{T::bloom, "light_knee", "Soft Knee", "Bloom", kNone, kNone, 100, " %"},
    FxSetting{T::bloom, "light_saturation", "Saturation", "Bloom", kNone, kNone, 100, " %"},
    FxSetting{T::bloom, "bloom_balance", "Halo Balance", "Bloom", kNone, kNone, 100, " %"},
    FxSetting{T::bloom, "light_color_mode", "Mode", "Color", kGlowColorModes, kGlowColorModeLabels},
    FxSetting{T::bloom, "shadow_color", "Color", "Color"},
    // Exponential Glow: Radius, Spread and Intensity, then its two colors.
    FxSetting{T::exponential_glow, "blur_radius", "Radius", "Glow"},
    FxSetting{T::exponential_glow, "spread_radius", "Spread", "Glow"},
    FxSetting{T::exponential_glow, "light_intensity", "Intensity", "Glow", kNone, kNone, 100, " %"},
    FxSetting{T::exponential_glow, "light_color_mode", "Mode", "Color", kGlowColorModes, kTwoColorModeLabels},
    FxSetting{T::exponential_glow, "glow_core_color", "Core Color", "Color"},
    FxSetting{T::exponential_glow, "shadow_color", "Outer Color", "Color"},
    FxSetting{T::halation, "blur_radius", "Radius", "Halation"},
    FxSetting{T::halation, "light_intensity", "Intensity", "Halation", kNone, kNone, 100, " %"},
    FxSetting{T::halation, "light_threshold", "Threshold", "Halation", kNone, kNone, 1, {}, .01},
    FxSetting{T::halation, "light_knee", "Soft Knee", "Halation", kNone, kNone, 100, " %"},
    FxSetting{T::halation, "light_saturation", "Saturation", "Halation", kNone, kNone, 100, " %"},
    FxSetting{T::halation, "halation_warmth", "Warmth", "Halation", kNone, kNone, 100, " %"},
    FxSetting{T::halation, "halation_protection", "Protection", "Halation", kNone, kNone, 100, " %"},
    FxSetting{T::halation, "light_color_mode", "Mode", "Color", kGlowColorModes, kGlowColorModeLabels},
    FxSetting{T::halation, "shadow_color", "Color", "Color"},
    FxSetting{T::streaks, "blur_radius", "Radius", "Streaks"},
    FxSetting{T::streaks, "light_intensity", "Intensity", "Streaks", kNone, kNone, 100, " %"},
    FxSetting{T::streaks, "light_threshold", "Threshold", "Streaks", kNone, kNone, 1, {}, .01},
    FxSetting{T::streaks, "light_knee", "Soft Knee", "Streaks", kNone, kNone, 100, " %"},
    FxSetting{T::streaks, "light_saturation", "Saturation", "Streaks", kNone, kNone, 100, " %"},
    FxSetting{T::streaks, "streaks_angle", "Angle", "Shape", kNone, kNone, 1, "°"},
    FxSetting{T::streaks, "streaks_fade", "Fade", "Shape", kNone, kNone, 100, " %"},
    FxSetting{T::streaks, "streaks_dispersion", "Dispersion", "Shape", kNone, kNone, 100, " %"},
    FxSetting{T::streaks, "streaks_spacing", "Spacing", "Shape"},
    FxSetting{T::streaks, "streaks_width", "Width", "Shape", kNone, kNone, 100, " %", .1},
    FxSetting{T::streaks, "streaks_count", "Count", "Shape", kNone, kNone, 1, {}, 1, 0},
    FxSetting{T::streaks, "light_color_mode", "Mode", "Color", kGlowColorModes, kGlowColorModeLabels},
    FxSetting{T::streaks, "shadow_color", "Color", "Color"},
    // Light Rays: Projection, Ramp Direction (Point/Parallel and Across/Along names on Booleans),
    // the ramp and occluders are in Attributes only.
    FxSetting{T::light_rays, "blur_radius", "Radius", "Rays"},
    FxSetting{T::light_rays, "light_intensity", "Intensity", "Rays", kNone, kNone, 100, " %"},
    FxSetting{T::light_rays, "projected_light_x", "Origin X", "Projection"},
    FxSetting{T::light_rays, "projected_light_y", "Origin Y", "Projection"},
    FxSetting{T::light_rays, "projected_rotation", "Direction", "Projection", kNone, kNone, 1, "°"},
    FxSetting{T::light_rays, "rays_cone", "Cone", "Projection", kNone, kNone, 1, "°"},
    FxSetting{T::light_rays, "projected_length", "Reach", "Projection"},
    FxSetting{T::light_rays, "projected_fade", "Distance Fade", "Projection", kNone, kNone, 100, " %"},
    FxSetting{T::light_rays, "projected_spread_angle", "Spread", "Projection", kNone, kNone, 1, "°", .1},
    FxSetting{T::light_rays, "rays_density", "Density", "Pattern"},
    FxSetting{T::light_rays, "rays_sharpness", "Sharpness", "Pattern", kNone, kNone, 100, " %"},
    FxSetting{T::light_rays, "rays_variation", "Variation", "Pattern", kNone, kNone, 100, " %"},
    FxSetting{T::light_rays, "rays_evolution", "Evolution", "Pattern", kNone, kNone, 1, {}, .01},
    FxSetting{T::light_rays, "rays_core_size", "Core Size", "Core"},
    FxSetting{T::light_rays, "rays_core_intensity", "Core Intensity", "Core", kNone, kNone, 100, " %"},
    FxSetting{T::light_rays, "light_color_mode", "Mode", "Color", kRayColorModes, kRayColorModeLabels},
    FxSetting{T::light_rays, "shadow_color", "Color", "Color"},
    FxSetting{T::nan_cleanup, "nan_cleanup.method", "Method", "Repair", core::nan_cleanup_method_names,
              core::nan_cleanup_method_labels},
    FxSetting{T::vignette, "vignette.source", "Source", "Contour", core::vignette_source_names,
              core::vignette_source_labels},
    FxSetting{T::vignette, "vignette.direction", "Direction", "Falloff", core::vignette_direction_names,
              core::vignette_direction_labels},
    FxSetting{T::vignette, "vignette.invert", "Invert", "Falloff"},
    FxSetting{T::vignette, "vignette.radius", "Feather Radius", "Falloff"},
    FxSetting{T::vignette, "vignette.offset", "Offset", "Falloff"},
    FxSetting{T::vignette, "vignette.bias", "Bias", "Falloff", kNone, kNone, 100, " %"},
    FxSetting{T::vignette, "vignette.roundness", "Roundness", "Falloff"},
    FxSetting{T::vignette, "vignette.inner_radius", "Inner Radius", "Falloff", kNone, kNone, 100, " %"},
    FxSetting{T::vignette, "vignette.color", "Color", "Color"},
    FxSetting{T::radial_blur, "radial_blur_mode", "Mode", "Blur", kRadialBlurModes, kRadialBlurModeLabels},
    FxSetting{T::radial_blur, "radial_blur_sharp", "Sharp", "Blur"},
    FxSetting{T::radial_blur, "radial_blur_distance", "Distance", "Blur"},
    FxSetting{T::radial_blur, "radial_blur_center_x", "Center X", "Center"},
    FxSetting{T::radial_blur, "radial_blur_center_y", "Center Y", "Center"},
    // The guide object picker is in Attributes only.
    FxSetting{T::path_blur, "path_blur_distance", "Path Offset", "Blur"},
    FxSetting{T::path_blur, "path_blur_radius", "Blur Radius", "Blur"},
    FxSetting{T::path_blur, "path_blur_strength", "Strength", "Blur"},
    FxSetting{T::pixelate, "pixelate_size", "Pixel Size", "Pixelate"},
    FxSetting{T::flow_blur, "flow_blur.length", "Length", "Blur", kNone, kNone, 1, {}, 1, 1},
    FxSetting{T::flow_blur, "flow_blur.scale", "Flow Scale", "Blur", kNone, kNone, 1, {}, 1, 1},
    FxSetting{T::flow_blur, "flow_blur.edge_protection", "Edge Protection", "Blur", kNone, kNone, 100, " %", 1, 1},
    node_graph_fx_source(T::slope_blur, "slope_blur.source", "Slope Source", "Blur", &core::EffectProperties::texture_source,
                         "Input image"),
    FxSetting{T::slope_blur, "slope_blur.mode", "Mode", "Blur", kSlopeBlurModes, kSlopeBlurModeLabels},
    FxSetting{T::slope_blur, "slope_blur.edge", "Edges", "Blur", core::raster_transform_edge_names, kEdgeLabels},
    FxSetting{T::slope_blur, "slope_blur.intensity", "Intensity", "Blur"},
    FxSetting{T::slope_blur, "slope_blur.samples", "Samples", "Blur", kNone, kNone, 1, {}, 1, 0},
    FxSetting{T::color_replace, "color_replace.source_color", "Source Color", "Colors"},
    FxSetting{T::color_replace, "color_replace.target_color", "Target Color", "Colors"},
    FxSetting{T::color_replace, "color_replace.tolerance", "Tolerance", "Match", kNone, kNone, 1, {}, .01},
    FxSetting{T::color_replace, "color_replace.softness", "Softness", "Match", kNone, kNone, 1, {}, .01},
    FxSetting{T::color_replace, "color_replace.preserve_shading", "Preserve Shading", "Match"},
    FxSetting{T::color_overlay, "overlay_color", "Color", "Overlay"},
    FxSetting{T::temperature_tint, "temperature_tint.temperature", "Temperature", "Balance"},
    FxSetting{T::temperature_tint, "temperature_tint.tint", "Tint", "Balance"},
    FxSetting{T::invert_colors, "invert_colors.channels", "Channels", "Invert", kInvertChannels,
              core::invert_colors_channels_labels},
    when({T::invert_colors, "invert_colors.amount", "RGB", "Invert", kNone, kNone, 100, " %", 1, 1}, kInvertTogether),
    when({T::invert_colors, "invert_colors.red", "Red", "Per Channel", kNone, kNone, 100, " %", 1, 1}, kInvertPerChannel),
    when({T::invert_colors, "invert_colors.green", "Green", "Per Channel", kNone, kNone, 100, " %", 1, 1},
         kInvertPerChannel),
    when({T::invert_colors, "invert_colors.blue", "Blue", "Per Channel", kNone, kNone, 100, " %", 1, 1}, kInvertPerChannel),
    when({T::invert_colors, "invert_colors.alpha", "Alpha", "Per Channel", kNone, kNone, 100, " %", 1, 1},
         kInvertPerChannel),
    FxSetting{T::posterize, "posterize.channels", "Channels", "Posterize", core::posterize_channels_names,
              core::posterize_channels_labels},
    // Before the level rows, so the Posterize section is not split by Per Channel.
    FxSetting{T::posterize, "posterize.smooth", "Smooth Levels", "Posterize"},
    when({T::posterize, "posterize.levels", "Levels", "Posterize"}, kPosterizeTogether),
    when({T::posterize, "posterize.red_levels", "Red Levels", "Per Channel"}, kPosterizePerChannel),
    when({T::posterize, "posterize.green_levels", "Green Levels", "Per Channel"}, kPosterizePerChannel),
    when({T::posterize, "posterize.blue_levels", "Blue Levels", "Per Channel"}, kPosterizePerChannel),
    FxSetting{T::noise_deform, "noise_deform_amount_x", "Amount X", "Amount"},
    FxSetting{T::noise_deform, "noise_deform_amount_y", "Amount Y", "Amount"},
    FxSetting{T::noise_deform, kNoiseBlock, {}, {}},
    // Graph Output is in Attributes only.
    node_graph_fx_source(T::object_image, "object_image.source", "Source", "Source",
                         &core::EffectProperties::object_image_source, "Owner"),
    FxSetting{T::object_image, "object_image.stage", "Stage", "Source",
              core::object_image_enum_names<core::ObjectImageStage>, kObjectImageStageLabels},
    FxSetting{T::object_image, "object_image.channel", "Channel", "Source",
              core::object_image_enum_names<core::ObjectImageChannel>, kObjectImageChannelLabels},
    FxSetting{T::combine_channels, "combine_channels.red_source", "Red From", "Channels",
              core::combine_channels_enum_names<core::CombineChannelsSource>, core::kCombineChannelsSourceLabels},
    FxSetting{T::combine_channels, "combine_channels.green_source", "Green From", "Channels",
              core::combine_channels_enum_names<core::CombineChannelsSource>, core::kCombineChannelsSourceLabels},
    FxSetting{T::combine_channels, "combine_channels.blue_source", "Blue From", "Channels",
              core::combine_channels_enum_names<core::CombineChannelsSource>, core::kCombineChannelsSourceLabels},
    FxSetting{T::combine_channels, "combine_channels.alpha_source", "Alpha From", "Channels",
              core::combine_channels_enum_names<core::CombineChannelsSource>, core::kCombineChannelsSourceLabels},
    FxSetting{T::noise, kNoiseBlock, {}, {}},
    FxSetting{T::noise, "texture_colorize", "Colorize", "Color"},
    // Sharpen: rows follow its Mode (and Remove for Angle), like the inspector.
    when({T::sharpen, "sharpen.mode", "Mode", "Sharpen", core::sharpen_mode_names, core::sharpen_mode_labels},
         kSharpenShown),
    when({T::sharpen, "sharpen.amount", "Amount", "Sharpen", kNone, kNone, 100, " %", 1, 1}, kSharpenShown),
    when({T::sharpen, "sharpen.radius", "Radius", "Sharpen", kNone, kNone, 1, {}, .1, 2}, kSharpenShown),
    when({T::sharpen, "sharpen.luminance_only", "Luminance Only", "Sharpen"}, kSharpenShown),
    when({T::sharpen, "sharpen.threshold", "Threshold", "Detail", kNone, kNone, 255, {}, 1, 1}, kSharpenShown),
    when({T::sharpen, "sharpen.reduce_noise", "Reduce Noise", "Detail", kNone, kNone, 100, " %", 1, 1}, kSharpenShown),
    when({T::sharpen, "sharpen.halo", "Halo Suppression", "Detail", kNone, kNone, 100, " %", 1, 1}, kSharpenShown),
    when({T::sharpen, "sharpen.remove", "Remove", "Mode Options", core::sharpen_remove_names,
          core::sharpen_remove_labels}, kSharpenShown),
    when({T::sharpen, "sharpen.angle", "Angle", "Mode Options", kNone, kNone, 1, "°", 1, 1}, kSharpenShown),
    when({T::sharpen, "sharpen.iterations", "Iterations", "Mode Options", kNone, kNone, 1, {}, 1, 1}, kSharpenShown),
    when({T::sharpen, "sharpen.shadow_fade", "Shadow Fade", "Tonal Protection", kNone, kNone, 100, " %", 1, 1},
         kSharpenShown),
    when({T::sharpen, "sharpen.highlight_fade", "Highlight Fade", "Tonal Protection", kNone, kNone, 100, " %", 1, 1},
         kSharpenShown),
    when({T::sharpen, "sharpen.tonal_width", "Tonal Width", "Tonal Protection", kNone, kNone, 100, " %", 1, 1},
         kSharpenShown),
    FxSetting{T::chromatic_aberration, "chromatic_aberration_channels", "Split Colors", "Aberration",
              core::kChromaticAberrationChannelNames, kChromaticChannelLabels},
    FxSetting{T::chromatic_aberration, "chromatic_aberration_distance", "Channel Offset", "Aberration"},
    FxSetting{T::chromatic_aberration, "chromatic_aberration_angle", "Angle", "Aberration", kNone, kNone, 1, "°"},
    FxSetting{T::chromatic_aberration, "chromatic_aberration_first_blend", "Middle Blend", "Blending", kBlendModeNames,
              kBlendModeLabels},
    FxSetting{T::chromatic_aberration, "chromatic_aberration_second_blend", "Top Blend", "Blending", kBlendModeNames,
              kBlendModeLabels},
    FxSetting{T::chromatic_aberration, "chromatic_aberration_background_aware", "Background Aware", "Blending"},
    FxSetting{T::threshold, "threshold.input", "Input", "Threshold", core::threshold_names<core::ThresholdInput>,
              core::threshold_input_labels},
    FxSetting{T::threshold, "threshold.mode", "Mode", "Threshold", core::threshold_names<core::ThresholdMode>,
              core::threshold_mode_labels},
    FxSetting{T::threshold, "threshold.threshold", "Threshold", "Threshold", kNone, kNone, 100, " %", 1, 1},
    when({T::threshold, "threshold.upper", "Upper Threshold", "Threshold", kNone, kNone, 100, " %", 1, 1},
         kThresholdRange),
    FxSetting{T::threshold, "threshold.softness", "Softness", "Threshold", kNone, kNone, 100, " %", 1, 1},
    when({T::threshold, "threshold.rgb_split", "RGB Split", "Threshold", kNone, kNone, 100, " %", 1, 1}, kThresholdRgb),
    when({T::threshold, "threshold.order", "Channel Order", "Threshold", core::threshold_names<core::ThresholdOrder>,
          core::threshold_order_labels}, kThresholdRgb),
    when({T::threshold, "threshold.rgb_output", "RGB Output", "Output", core::threshold_names<core::ThresholdRgbOutput>,
          core::threshold_rgb_output_labels}, kThresholdRgb),
    when({T::threshold, "threshold.output", "Output", "Output", core::threshold_names<core::ThresholdOutput>,
          core::threshold_output_labels}, kThresholdScalar),
    when({T::threshold, "threshold.low_color", "Rejected Color", "Output"}, kThresholdColors),
    when({T::threshold, "threshold.high_color", "Accepted Color", "Output"}, kThresholdColors),
    FxSetting{T::kuwahara, "kuwahara.mode", "Mode", "Kuwahara", core::kuwahara_mode_names, core::kuwahara_mode_labels},
    when({T::kuwahara, "kuwahara.radius", "Radius", "Kuwahara"}, kKuwaharaShown),
    when({T::kuwahara, "kuwahara.anisotropy", "Anisotropy", "Kuwahara", kNone, kNone, 100, " %"}, kKuwaharaShown),
    when({T::kuwahara, "kuwahara.sharpness", "Sharpness", "Kuwahara"}, kKuwaharaShown),
    when({T::kuwahara, "kuwahara.smoothing", "Smoothing", "Kuwahara"}, kKuwaharaShown),
    // Mosaic: Voronoi and Chevron rows follow the Mode; placement folds like the inspector's.
    FxSetting{T::mosaic, "mosaic.mode", "Mode", "Mosaic", core::mosaic_mode_names, core::mosaic_mode_labels},
    FxSetting{T::mosaic, "mosaic.size", "Tile Size", "Mosaic"},
    FxSetting{T::mosaic, "mosaic.gap", "Gap", "Mosaic", kNone, kNone, 100, " %"},
    when({T::mosaic, "mosaic.irregularity", "Irregularity", "Mosaic", kNone, kNone, 100, " %"}, kMosaicShown),
    when({T::mosaic, "mosaic.evolve", "Evolve", "Mosaic"}, kMosaicShown),
    when({T::mosaic, "mosaic.chevron_width", "Chevron Width", "Mosaic", kNone, kNone, 100, " %"}, kMosaicShown),
    when({T::mosaic, "mosaic.chevron_height", "Chevron Height", "Mosaic", kNone, kNone, 100, " %"}, kMosaicShown),
    FxSetting{T::mosaic, "mosaic.clamp_edges", "Clamp Edge Samples", "Mosaic"},
    FxSetting{T::mosaic, "mosaic.rotation", "Rotation", "Grid Placement", kNone, kNone, 1, "°"},
    FxSetting{T::mosaic, "mosaic.offset_x", "Offset X", "Grid Placement"},
    FxSetting{T::mosaic, "mosaic.offset_y", "Offset Y", "Grid Placement"},
    // The Distance → Strength curve is in Attributes only.
    FxSetting{T::swirl, "swirl.strength", "Strength", "Swirl", kNone, kNone, 1, "°"},
    FxSetting{T::swirl, "swirl.distance", "Distance", "Swirl"},
    FxSetting{T::swirl, "swirl.center_x", "Center X", "Swirl"},
    FxSetting{T::swirl, "swirl.center_y", "Center Y", "Swirl"},
    FxSetting{T::hue_saturation_luminance, "adjustment_mix", "Mix", "Adjust", kNone, kNone, 100, " %"},
    when({T::hue_saturation_luminance, "hue_shift", "Hue", "Adjust", kNone, kNone, 1, "°"}, kColorizeOff),
    when({T::hue_saturation_luminance, "saturation", "Saturation", "Adjust", kNone, kNone, 100, " %"}, kColorizeOff),
    FxSetting{T::hue_saturation_luminance, "luminance", "Luminance", "Adjust", kNone, kNone, 100, " %"},
    FxSetting{T::hue_saturation_luminance, "colorize", "Colorize", "Colorize"},
    when({T::hue_saturation_luminance, "colorize_hue", "Hue", "Colorize", kNone, kNone, 1, "°"}, kColorizeOn),
    when({T::hue_saturation_luminance, "colorize_saturation", "Saturation", "Colorize", kNone, kNone, 100, " %"},
         kColorizeOn),
    FxSetting{T::brightness_contrast_gamma, "adjustment_mix", "Mix", "Adjust", kNone, kNone, 100, " %"},
    FxSetting{T::brightness_contrast_gamma, "brightness", "Brightness", "Adjust", kNone, kNone, 100, " %"},
    FxSetting{T::brightness_contrast_gamma, "contrast", "Contrast", "Adjust", kNone, kNone, 100, " %"},
    FxSetting{T::brightness_contrast_gamma, "gamma", "Gamma", "Adjust", kNone, kNone, 1, {}, .01, 3},
    FxSetting{T::brightness_contrast_gamma, "linear_light", "Linear Light", "Adjust"},
    // Shadows/Highlights: the inspector's groups. Mix ends the card so each section stays whole.
    FxSetting{T::shadows_highlights, "shadows_highlights.shadow_amount", "Amount", "Shadows", kNone, kNone, 100, " %"},
    FxSetting{T::shadows_highlights, "shadows_highlights.shadow_width", "Tonal Width", "Shadows", kNone, kNone, 100,
              " %"},
    FxSetting{T::shadows_highlights, "shadows_highlights.shadow_radius", "Radius", "Shadows"},
    FxSetting{T::shadows_highlights, "shadows_highlights.highlight_amount", "Amount", "Highlights", kNone, kNone, 100,
              " %"},
    FxSetting{T::shadows_highlights, "shadows_highlights.highlight_width", "Tonal Width", "Highlights", kNone, kNone,
              100, " %"},
    FxSetting{T::shadows_highlights, "shadows_highlights.highlight_radius", "Radius", "Highlights"},
    FxSetting{T::shadows_highlights, "shadows_highlights.color_correction", "Color", "Adjustments", kNone, kNone, 100,
              " %"},
    FxSetting{T::shadows_highlights, "shadows_highlights.midtone_contrast", "Contrast", "Adjustments", kNone, kNone, 100,
              " %"},
    FxSetting{T::shadows_highlights, "shadows_highlights.black_clip", "Black Clip", "Adjustments", kNone, kNone, 100,
              " %"},
    FxSetting{T::shadows_highlights, "shadows_highlights.white_clip", "White Clip", "Adjustments", kNone, kNone, 100,
              " %"},
    FxSetting{T::shadows_highlights, "adjustment_mix", "Mix", "Adjustments", kNone, kNone, 100, " %"},
    FxSetting{T::erode_dilate, "morphology.neighborhood", "Neighborhood", "Shape",
              core::morphology_neighborhood_names, kNeighborhoodLabels},
    FxSetting{T::erode_dilate, "morphology.distance", "Distance", "Shape"},
    FxSetting{T::erode_dilate, "morphology.angle", "Angle", "Shape", kNone, kNone, 1, "°", 1, 1},
    FxSetting{T::erode_dilate, "morphology.aspect", "Aspect", "Shape", kNone, kNone, 1, " %", 1, 1},
    FxSetting{T::erode_dilate, "morphology.alpha_only", "Alpha Only", "Shape"},
    FxSetting{T::erode_dilate, "morphology.brightness_response", "Brightness", "Shape", kNone,
              kNone, 1, " %", 1, 1},
    // The Falloff Profile curve is in Attributes only.
    FxSetting{T::erode_dilate, "morphology.highlight_threshold", "Threshold", "Highlights", kNone, kNone, 1,
              " %", 1, 1},
    FxSetting{T::erode_dilate, "morphology.highlight_knee", "Knee", "Highlights", kNone, kNone, 1, " %", 1, 1},
    FxSetting{T::erode_dilate, "morphology.falloff", "Falloff", "Highlights", kNone, kNone, 1, " %", 1, 1},
    FxSetting{T::erode_dilate, "morphology.fringe", "Fringe", "Highlights", kNone, kNone, 1, " %", 1, 1},
    FxSetting{T::erode_dilate, "morphology.edge_quality", "Edge Quality", "Highlights",
              core::morphology_edge_quality_names, kEdgeQualityLabels},
    // Stroke: the Pattern object picker and the gradient ramp are in Attributes only.
    FxSetting{T::stroke, "stroke.size", "Size", "Structure"},
    FxSetting{T::stroke, "stroke.position", "Position", "Structure", core::stroke_fx_enum_names<core::StrokeFxPosition>,
              core::stroke_fx_enum_labels<core::StrokeFxPosition>},
    FxSetting{T::stroke, "stroke.fill", "Fill Type", "Fill", core::stroke_fx_enum_names<core::StrokeFxFill>,
              core::stroke_fx_enum_labels<core::StrokeFxFill>},
    when({T::stroke, "stroke.color", "Color", "Fill"}, kStrokeColor),
    when({T::stroke, "stroke.gradient_style", "Style", "Fill", core::stroke_fx_enum_names<core::StrokeFxGradientStyle>,
          core::stroke_fx_enum_labels<core::StrokeFxGradientStyle>}, kStrokeGradient),
    when({T::stroke, "stroke.gradient_reverse", "Reverse", "Fill"}, kStrokeGradient),
    when({T::stroke, "stroke.gradient_angle", "Angle", "Fill", kNone, kNone, 1, "°"}, kStrokeAcross),
    when({T::stroke, "stroke.gradient_scale", "Scale", "Fill", kNone, kNone, 1, " %"}, kStrokeAcross),
    when({T::stroke, "stroke.pattern_scale", "Pattern Scale", "Fill", kNone, kNone, 1, " %"}, kStrokeShown),
    when({T::stroke, "stroke.pattern_angle", "Pattern Angle", "Fill", kNone, kNone, 1, "°"}, kStrokeShown),
    FxSetting{T::round_corners, "round_corners.convex_radius", "Convex Radius", "Corners"},
    FxSetting{T::round_corners, "round_corners.concave_radius", "Concave Radius", "Corners"},
    FxSetting{T::round_corners, "round_corners.keep_thin_parts", "Keep Thin Parts", "Corners"},
    // Transform: the inspector's groups. The canvas box (held V) edits the same settings.
    FxSetting{T::transform, "transform.position_x", "Position X", "Transform"},
    FxSetting{T::transform, "transform.position_y", "Position Y", "Transform"},
    FxSetting{T::transform, "transform.rotation", "Rotation", "Transform", kNone, kNone, 1, "°"},
    FxSetting{T::transform, "transform.uniform_scale", "Link Scale", "Transform"},
    FxSetting{T::transform, "transform.scale_x", "Scale X", "Transform", kNone, kNone, 100, " %"},
    when({T::transform, "transform.scale_y", "Scale Y", "Transform", kNone, kNone, 100, " %"}, kTransformUnlinked),
    FxSetting{T::transform, "transform.pivot_x", "Pivot X", "Pivot"},
    FxSetting{T::transform, "transform.pivot_y", "Pivot Y", "Pivot"},
    FxSetting{T::transform, "transform.wrap", "Wrap Pixels", "Edges"},
    when({T::transform, "transform.edge", "Edge Sampling", "Edges", core::raster_transform_edge_names, kEdgeLabels},
         kTransformUnwrapped),
    FxSetting{T::transform, "transform.resampling", "Resampling", "Edges", kResamplingNames, kResamplingLabels},
    FxSetting{T::transform, "transform.anti_alias", "Anti-aliasing", "Edges"},
    // Merge: its Merge tab, then the Transform controls that move Front. Channels are toggles.
    with_help({T::merge, "blend_mode", "Apply Mode", "Merge", kBlendModeNames, kBlendModeLabels},
              "FxGraphMergeApplyMode"),
    with_help({T::merge, "opacity", "Blend", "Merge", kNone, kNone, 100, " %"}, "FxGraphMergeBlend"),
    when({T::merge, "merge.operation", "Operator", "Merge", core::merge_enum_names<core::MergeOperator>,
          kMergeOperatorLabels}, kMergeNormal),
    when({T::merge, "merge.subtractive_additive", "Subtract – Add", "Merge", kNone, kNone, 100, " %"}, kMergeNormal),
    FxSetting{T::merge, "merge.alpha_gain", "Alpha Gain", "Merge", kNone, kNone, 100, " %"},
    when({T::merge, "merge.burn_in", "Burn In", "Merge", kNone, kNone, 100, " %"}, kMergeNormal),
    FxSetting{T::merge, "merge.gain", "Gain", "Merge"},
    FxSetting{T::merge, "merge.red", "Red", "Channels"},
    FxSetting{T::merge, "merge.green", "Green", "Channels"},
    FxSetting{T::merge, "merge.blue", "Blue", "Channels"},
    FxSetting{T::merge, "merge.alpha", "Alpha", "Channels"},
    FxSetting{T::merge, "transform.position_x", "Position X", "Front Transform"},
    FxSetting{T::merge, "transform.position_y", "Position Y", "Front Transform"},
    FxSetting{T::merge, "transform.rotation", "Rotation", "Front Transform", kNone, kNone, 1, "°"},
    FxSetting{T::merge, "transform.uniform_scale", "Link Scale", "Front Transform"},
    FxSetting{T::merge, "transform.scale_x", "Scale X", "Front Transform", kNone, kNone, 100, " %"},
    when({T::merge, "transform.scale_y", "Scale Y", "Front Transform", kNone, kNone, 100, " %"}, kTransformUnlinked),
    FxSetting{T::merge, "transform.pivot_x", "Pivot X", "Pivot"},
    FxSetting{T::merge, "transform.pivot_y", "Pivot Y", "Pivot"},
    FxSetting{T::merge, "transform.wrap", "Wrap Pixels", "Edges"},
    when({T::merge, "transform.edge", "Edge Sampling", "Edges", core::raster_transform_edge_names, kEdgeLabels},
         kTransformUnwrapped),
    FxSetting{T::merge, "transform.resampling", "Resampling", "Edges", kResamplingNames, kResamplingLabels},
    FxSetting{T::merge, "transform.anti_alias", "Anti-aliasing", "Edges"},
    // Switch and the Repeat zone (its End node; Repeat Begin's card shows sockets only).
    FxSetting{T::fx_switch, "switch_index", "Index", "Switch"},
    FxSetting{T::fx_repeat, "repeat.iterations", "Iterations", "Repeat"},
    FxSetting{T::fx_repeat, "repeat.output", "Keep", "Repeat", core::kRepeatOutputs, kRepeatKeepLabels},
    when({T::fx_repeat, "repeat.draw_order", "Draw Order", "Repeat", core::kRepeatDrawOrders, kRepeatDrawOrderLabels},
         kRepeatKeepsAll),
    when({T::fx_repeat, "repeat.include_source", "Include Source", "Repeat"}, kRepeatKeepsAll),
    // Lens Distortion: the inspector's sections. Its K1/K2 aliases under Optical Coefficients
    // are Distortion and Edge Curvature here.
    FxSetting{T::lens_distortion, "lens_distortion.k1", "Distortion", "Lens", kNone, kNone, 100, " %"},
    FxSetting{T::lens_distortion, "lens_distortion.k2", "Edge Curvature", "Lens", kNone, kNone, 100, " %"},
    FxSetting{T::lens_distortion, "lens_distortion.center_x", "Center X", "Lens"},
    FxSetting{T::lens_distortion, "lens_distortion.center_y", "Center Y", "Lens"},
    FxSetting{T::lens_distortion, "lens_distortion.lens_scale", "Lens Scale", "Lens", kNone, kNone, 100, " %"},
    FxSetting{T::lens_distortion, "lens_distortion.direction", "Direction", "Lens",
              core::lens_enum_names<core::LensDirection>, kLensDirectionLabels},
    FxSetting{T::lens_distortion, "lens_distortion.influence", "Influence", "Lens", kNone, kNone, 100, " %"},
    FxSetting{T::lens_distortion, "lens_distortion.k3", "K3", "Optical Coefficients", kNone, kNone, 1, {}, .01, 3},
    FxSetting{T::lens_distortion, "lens_distortion.p1", "P1", "Optical Coefficients", kNone, kNone, 1, {}, .01, 3},
    FxSetting{T::lens_distortion, "lens_distortion.p2", "P2", "Optical Coefficients", kNone, kNone, 1, {}, .01, 3},
    FxSetting{T::lens_distortion, "lens_distortion.squeeze", "Anamorphic Squeeze", "Anamorphic", kNone, kNone, 100,
              " %"},
    FxSetting{T::lens_distortion, "lens_distortion.axis_angle", "Axis Angle", "Anamorphic", kNone, kNone, 1, "°"},
    FxSetting{T::lens_distortion, "lens_distortion.model", "Model", "Fisheye", core::lens_enum_names<core::LensModel>,
              kLensModelLabels},
    when({T::lens_distortion, "lens_distortion.projection", "Projection", "Fisheye",
          core::lens_enum_names<core::LensProjection>, kLensProjectionLabels}, kLensFisheye),
    when({T::lens_distortion, "lens_distortion.fov", "Field of View", "Fisheye", kNone, kNone, 1, "°"}, kLensFisheye),
    FxSetting{T::lens_distortion, "lens_distortion.output_scale", "Output Scale", "Output", kNone, kNone, 100, " %"},
    FxSetting{T::lens_distortion, "lens_distortion.max_expansion", "Maximum Expansion", "Output", kNone, kNone, 100,
              " %"},
    FxSetting{T::lens_distortion, "lens_distortion.edge", "Edge Sampling", "Output", core::raster_transform_edge_names,
              kEdgeLabels},
    FxSetting{T::lens_distortion, "lens_distortion.bounds", "Output Bounds", "Output",
              core::lens_enum_names<core::LensBounds>, kLensBoundsLabels},
    // Film Grain: Seamless (only inside a Pattern) and Randomize Seed are in Attributes only.
    FxSetting{T::film_grain, "film_grain_amount", "Amount", "Grain", kNone, kNone, 100, " %"},
    FxSetting{T::film_grain, "film_grain_size", "Size", "Grain", kNone, kNone, 1, {}, .25},
    FxSetting{T::film_grain, "film_grain_roughness", "Roughness", "Grain", kNone, kNone, 100, " %"},
    FxSetting{T::film_grain, "film_grain_softness", "Softness", "Grain", kNone, kNone, 100, " %"},
    FxSetting{T::film_grain, "film_grain_monochromatic", "Monochromatic", "Grain"},
    FxSetting{T::film_grain, "film_grain_mapping", "Mapping", "Grain", kSpaceNames, kSpaceLabels},
    when({T::film_grain, "film_grain_color_amount", "Color Amount", "Grain", kNone, kNone, 100, " %"}, kGrainColored),
    FxSetting{T::film_grain, "film_grain_shadows", "Shadows", "Tonal Response", kNone, kNone, 100, " %"},
    FxSetting{T::film_grain, "film_grain_midtones", "Midtones", "Tonal Response", kNone, kNone, 100, " %"},
    FxSetting{T::film_grain, "film_grain_highlights", "Highlights", "Tonal Response", kNone, kNone, 100, " %"},
    FxSetting{T::film_grain, "film_grain_seed", "Seed", "Evolution", kNone, kNone, 1, {}, 1, 0},
    FxSetting{T::film_grain, "film_grain_evolution", "Evolution", "Evolution"},
    // Levels: the Master RGB channel only. The inspector's channel tabs choose which channel its
    // fields edit (view state); Red, Green, Blue and Alpha levels are in Attributes.
    FxSetting{T::levels, "levels.master.input_black", "Black", "Input Levels", kNone, kNone, 100, " %", .5},
    FxSetting{T::levels, "levels.master.input_white", "White", "Input Levels", kNone, kNone, 100, " %", .5},
    FxSetting{T::levels, "levels.master.gamma", "Midtone Gamma", "Input Levels", kNone, kNone, 1, {}, .01, 3},
    FxSetting{T::levels, "levels.master.output_black", "Black", "Output Levels", kNone, kNone, 100, " %", .5},
    FxSetting{T::levels, "levels.master.output_white", "White", "Output Levels", kNone, kNone, 100, " %", .5},
    // Lens Flare: the flare's own values, in its inspector's sections. Elements, groups, the Light
    // Object, occluders, the dirt image, the surface variation and presets are in Attributes.
    lens_flare_number("lens_flare.strength", "Flare"),
    FxSetting{T::lens_flare, "lens_flare.source_mode", "Mode", "Light Source", core::lens_flare_source_mode_names,
              core::lens_flare_source_mode_labels},
    lens_flare_number("lens_flare.spot_threshold", "Light Source", kLensFlareShown),
    lens_flare_number("lens_flare.spot_spacing", "Light Source", kLensFlareShown),
    lens_flare_number("lens_flare.spot_size_by_area", "Light Source", kLensFlareShown),
    lens_flare_number("lens_flare.spot_stability", "Light Source", kLensFlareShown),
    lens_flare_number("lens_flare.spot_color_from_image", "Light Source", kLensFlareShown),
    // "Intensity from Brightness" does not fit beside its value on a card.
    [] {
      auto setting = lens_flare_number("lens_flare.spot_intensity_from_brightness", "Light Source", kLensFlareShown);
      setting.label = "Intensity by Luma";
      return setting;
    }(),
    lens_flare_number("lens_flare.position_x", "Light Source", kLensFlareShown),
    lens_flare_number("lens_flare.position_y", "Light Source", kLensFlareShown),
    lens_flare_number("lens_flare.offset_x", "Light Source", kLensFlareShown),
    lens_flare_number("lens_flare.offset_y", "Light Source", kLensFlareShown),
    FxSetting{T::lens_flare, "lens_flare.light_color", "Light Color", "Light Source"},
    lens_flare_number("lens_flare.source_size", "Light Source"),
    lens_flare_number("lens_flare.center_offset_x", "Light Source"),
    lens_flare_number("lens_flare.center_offset_y", "Light Source"),
    lens_flare_number("lens_flare.intensity", "Look"),
    lens_flare_number("lens_flare.size", "Look"),
    lens_flare_number("lens_flare.anamorphic", "Look"),
    lens_flare_number("lens_flare.chromatic", "Look"),
    lens_flare_number("lens_flare.ghosts", "Look"),
    lens_flare_number("lens_flare.lens_dirt", "Look"),
    lens_flare_number("lens_flare.fog_evolution", "Look"),
    lens_flare_number("lens_flare.flicker", "Look"),
    lens_flare_number("lens_flare.flicker_speed", "Look"),
    FxSetting{T::lens_flare, "lens_flare.flicker_style", "Style", "Look", core::lens_flare_flicker_style_names,
              core::lens_flare_flicker_style_labels},
    lens_flare_number("lens_flare.flicker_seed", "Look"),
    lens_flare_number("lens_flare.aperture_blades", "Aperture"),
    lens_flare_number("lens_flare.aperture_roundness", "Aperture"),
    lens_flare_number("lens_flare.aperture_rotation", "Aperture"),
    FxSetting{T::lens_flare, "lens_flare.dirt_source", "Dirt Source", "Lens Surface", core::lens_flare_dirt_source_names,
              core::lens_flare_dirt_source_labels},
    when({T::lens_flare, "lens_flare.dirt_surface", "Surface", "Lens Surface", core::lens_flare_surface_names,
          core::lens_flare_surface_labels}, kLensFlareShown),
    when(node_graph_fx_source(T::lens_flare, "lens_flare.dirt_image", "Dirt Image", "Lens Surface",
                              &core::EffectProperties::lens_flare_dirt_image, "Generated dirt"), kLensFlareShown),
    lens_flare_number("lens_flare.dirt_dust", "Lens Surface", kLensFlareShown),
    lens_flare_number("lens_flare.dirt_smudges", "Lens Surface", kLensFlareShown),
    lens_flare_number("lens_flare.dirt_fingerprints", "Lens Surface", kLensFlareShown),
    lens_flare_number("lens_flare.dirt_scratches", "Lens Surface", kLensFlareShown),
    lens_flare_number("lens_flare.dirt_density", "Lens Surface", kLensFlareShown),
    lens_flare_number("lens_flare.dirt_scale", "Lens Surface", kLensFlareShown),
    lens_flare_number("lens_flare.dirt_seed", "Lens Surface", kLensFlareShown),
    when({T::lens_flare, "lens_flare.use_member_color", "Use Member Color", "Lights"}, kLensFlareLights),
    when({T::lens_flare, "lens_flare.use_member_opacity", "Use Member Opacity", "Lights"}, kLensFlareLights),
    when({T::lens_flare, "lens_flare.use_member_size", "Use Member Size", "Lights"}, kLensFlareLights),
    when({T::lens_flare, "lens_flare.normalize", "Normalize", "Lights"}, kLensFlareLights),
    lens_flare_number("lens_flare.max_lights", "Lights", kLensFlareLights),
    lens_flare_number("lens_flare.center_falloff", "Lights", kLensFlareLights),
    lens_flare_number("lens_flare.vary_intensity", "Lights", kLensFlareLights),
    lens_flare_number("lens_flare.vary_rotation", "Lights", kLensFlareLights),
    lens_flare_number("lens_flare.vary_spacing", "Lights", kLensFlareLights),
    lens_flare_number("lens_flare.variation_seed", "Lights", kLensFlareLights),
    FxSetting{T::lens_flare, "lens_flare.show", "Show", "Output", core::lens_flare_show_names,
              core::lens_flare_show_labels},
    FxSetting{T::lens_flare, "lens_flare.quality", "Quality", "Output", core::lens_flare_quality_names,
              core::lens_flare_quality_labels},
    // Organic Flow: the Source Remap curve is in Attributes.
    FxSetting{T::organic_flow, "organic_flow.pattern_scale", "Pattern Scale", "Flow"},
    FxSetting{T::organic_flow, "organic_flow.growth", "Growth", "Flow", kNone, kNone, 100, " %"},
    FxSetting{T::organic_flow, "organic_flow.flow", "Flow", "Flow"},
    FxSetting{T::organic_flow, "organic_flow.speed", "Speed", "Flow", kNone, kNone, 100, " %"},
    FxSetting{T::organic_flow, "organic_flow.source_influence", "Source Influence", "Source", kNone, kNone, 100, " %"},
    FxSetting{T::organic_flow, "organic_flow.restore", "Restore", "Source", kNone, kNone, 100, " %"},
    FxSetting{T::organic_flow, "organic_flow.source_channel", "Source Channel", "Source", kOrganicChannels,
              kOrganicChannelLabels},
    FxSetting{T::organic_flow, "organic_flow.source_invert", "Invert Source", "Source"},
    FxSetting{T::organic_flow, kNoiseBlock, {}, {}},
    // Transition: the custom curve and luma map sources and the noise remap are in Attributes. Its
    // "Shape / Direction" and "Pattern / Timing" titles use "and": "/" nests card sections.
    FxSetting{T::transition, "transition.mode", "Mode", "Transition", core::transition_enum_names<core::TransitionMode>,
              kTransitionModeLabels},
    FxSetting{T::transition, "transition.progress", "Progress", "Transition", kNone, kNone, 100, " %"},
    FxSetting{T::transition, "transition.softness", "Softness", "Transition", kNone, kNone, 100, " %"},
    FxSetting{T::transition, "transition.reveal", "Reveal content", "Transition"},
    FxSetting{T::transition, "transition.reverse", "Reverse", "Transition"},
    when({T::transition, "transition.shape", "Shape", "Shape and Direction",
          core::transition_enum_names<core::TransitionShape>, kTransitionShapeLabels}, kTransitionShown),
    when(node_graph_fx_source(T::transition, "transition.shape_source", "Curve Source", "Shape and Direction",
                              &core::EffectProperties::transition_shape_source, "None (bypassed)"), kTransitionCurve),
    when({T::transition, "transition.pattern", "Pattern", "Shape and Direction",
          core::transition_enum_names<core::TransitionPattern>, kTransitionPatternLabels}, kTransitionShown),
    when({T::transition, "transition.luma", "Luma source", "Shape and Direction",
          core::transition_enum_names<core::TransitionLuma>, kTransitionLumaLabels}, kTransitionShown),
    FxSetting{T::transition, "transition.angle", "Angle", "Shape and Direction", kNone, kNone, 1, "°"},
    when({T::transition, "transition.center_x", "Center X", "Shape and Direction", kNone, kNone, 100, " %"},
         kTransitionShown),
    when({T::transition, "transition.center_y", "Center Y", "Shape and Direction", kNone, kNone, 100, " %"},
         kTransitionShown),
    when({T::transition, "transition.balance", "Balance", "Shape and Direction", kNone, kNone, 100, " %"},
         kTransitionShown),
    when({T::transition, "transition.aspect", "Aspect", "Shape and Direction", kNone, kNone, 1, {}, .01}, kTransitionShown),
    when({T::transition, "transition.segments", "Segments", "Shape and Direction"}, kTransitionShown),
    when({T::transition, "transition.points", "Points", "Shape and Direction"}, kTransitionShown),
    when({T::transition, "transition.inner_radius", "Inner Radius", "Shape and Direction", kNone, kNone, 100, " %"},
         kTransitionShown),
    when({T::transition, "transition.stroke_width", "Stroke Width", "Shape and Direction", kNone, kNone, 100, " %"},
         kTransitionShown),
    when({T::transition, "transition.columns", "Columns", "Pattern and Timing"}, kTransitionShown),
    when({T::transition, "transition.rows", "Rows", "Pattern and Timing"}, kTransitionShown),
    when({T::transition, "transition.order", "Order", "Pattern and Timing",
          core::transition_enum_names<core::TransitionOrder>, kTransitionOrderLabels}, kTransitionShown),
    when({T::transition, "transition.stagger", "Stagger", "Pattern and Timing", kNone, kNone, 100, " %"},
         kTransitionShown),
    when({T::transition, "transition.random_order", "Order Randomness", "Pattern and Timing", kNone, kNone, 100, " %"},
         kTransitionShown),
    when({T::transition, "transition.random_timing", "Timing Variation", "Pattern and Timing", kNone, kNone, 100, " %"},
         kTransitionShown),
    when({T::transition, "transition.seed", "Seed", "Pattern and Timing"}, kTransitionShown),
    when(node_graph_fx_source(T::transition, "transition.luma_source", "Map Source", "Mode Details",
                              &core::EffectProperties::transition_luma_source, "None (bypassed)"), kTransitionImage),
    when({T::transition, "transition.slide_distance", "Travel", "Mode Details", kNone, kNone, 100, " %"},
         kTransitionShown),
    when({T::transition, "transition.luma_contrast", "Contrast", "Mode Details", kNone, kNone, 1, {}, .01},
         kTransitionShown),
    when({T::transition, "transition.luma_bias", "Bias", "Mode Details", kNone, kNone, 100, " %"}, kTransitionShown),
    when({T::transition, "transition.map_scale", "Map Scale", "Mode Details", kNone, kNone, 100, " %"},
         kTransitionShown),
    when({T::transition, "transition.map_x", "Map X", "Mode Details", kNone, kNone, 100, " %"}, kTransitionShown),
    when({T::transition, "transition.map_y", "Map Y", "Mode Details", kNone, kNone, 100, " %"}, kTransitionShown),
    when({T::transition, kNoiseBlock, {}, {}}, kTransitionNoise),
};
}  // namespace

std::span<const NodeGraphFxSetting> node_graph_fx_settings() {
  // This file's kinds first, then each category table's.
  static const auto settings = [] {
    std::vector<NodeGraphFxSetting> result(kSettings.begin(), kSettings.end());
    for (const auto table : {node_graph_fx_color_settings(), node_graph_fx_stylize_settings(),
                              node_graph_fx_generate_settings(), node_graph_fx_map_settings(),
                              node_graph_fx_media_settings()})
      result.insert(result.end(), table.begin(), table.end());
    return result;
  }();
  return settings;
}

const core::ScalarNoiseSettings* node_graph_fx_noise(const core::EffectEntry& effect) {
  switch (effect.type) {
    case T::noise: return &effect.noise_texture.noise;
    case T::noise_deform: return &effect.noise_deform_noise;
    case T::organic_flow: return &effect.organic_flow.noise;
    case T::transition: return &effect.transition_noise;
    default: return nullptr;
  }
}
}  // namespace vecto::ui::windows
