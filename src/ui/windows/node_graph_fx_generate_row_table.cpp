#include "node_graph_fx_generate_row_table.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/blend_color_space.hpp"
#include "vecto/core/contour_lines.hpp"
#include "vecto/core/edge_smoothing.hpp"
#include "vecto/core/lenia.hpp"
#include "vecto/core/reaction_diffusion.hpp"
#include "vecto/core/remove_small_details.hpp"
#include "vecto/core/sdf_blend_effect.hpp"
#include "vecto/core/seamless_blend.hpp"
#include "vecto/core/simulation_flow.hpp"
#include "vecto/core/speed_lines.hpp"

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
constexpr auto kContourSpacing = [](const core::EffectEntry& effect, std::string_view) {
  return effect.contour.distribution == core::ContourDistribution::spacing;
};
constexpr auto kContourSolid = [](const core::EffectEntry& effect, std::string_view) {
  return !effect.contour.gradient;
};
constexpr auto kContourRamp = [](const core::EffectEntry& effect, std::string_view) {
  return effect.contour.gradient;
};
constexpr auto kSeamlessBlendShown = [](const core::EffectEntry& effect, std::string_view field) {
  return core::seamless_blend_parameter_applies(effect.seamless_blend, field);
};
constexpr auto kSpeedLinesShown = [](const core::EffectEntry& effect, std::string_view field) {
  return core::speed_lines_property_applies(effect.speed_lines, field, true);
};
constexpr bool live(core::ReactionDiffusionMode mode) {
  return mode == core::ReactionDiffusionMode::live;
}
constexpr auto kReactionLive = [](const core::EffectEntry& effect, std::string_view) {
  return live(effect.reaction_diffusion.mode);
};
constexpr auto kReactionTimeline = [](const core::EffectEntry& effect, std::string_view) {
  return !live(effect.reaction_diffusion.mode);
};
constexpr auto kReactionFrozen = [](const core::EffectEntry& effect, std::string_view) {
  return live(effect.reaction_diffusion.mode) && effect.reaction_diffusion.frozen != nullptr;
};
constexpr auto kLeniaRing2 = [](const core::EffectEntry& effect, std::string_view) {
  return effect.lenia.rings >= 2;
};
constexpr auto kLeniaRing3 = [](const core::EffectEntry& effect, std::string_view) {
  return effect.lenia.rings >= 3;
};
constexpr auto kLeniaSpread = [](const core::EffectEntry& effect, std::string_view) {
  return live(effect.lenia.mode) && !effect.lenia.wrap_edges;
};
constexpr auto kLeniaTimeline = [](const core::EffectEntry& effect, std::string_view) {
  return !live(effect.lenia.mode);
};
constexpr auto kLeniaFrozen = [](const core::EffectEntry& effect, std::string_view) {
  return live(effect.lenia.mode) && effect.lenia.frozen != nullptr;
};
constexpr auto kRemoveSmallDetailsShown = [](const core::EffectEntry& effect, std::string_view field) {
  return core::remove_small_details_parameter_applies(effect.remove_small_details, field);
};
constexpr auto kEdgeSmoothingShown = [](const core::EffectEntry& effect, std::string_view field) {
  return core::edge_smoothing_parameter_applies(effect.edge_smoothing, field);
};

// The inspectors' mode names where core has none.
constexpr std::array<std::string_view, 7> kContourSourceLabels{"Luminosity", "Hue", "Saturation", "R", "G", "B", "A"};
constexpr std::array<std::string_view, 3> kContourStartLabels{"Center", "Max", "Min"};
constexpr std::array<std::string_view, 2> kContourDistributionLabels{"Divide", "Spacing"};

template <class E>
constexpr std::span<const std::string_view> contour_names() {
  return core::contour_enum_names<E>;
}

// A Speed Lines or Rain Drops number row, scale and suffix as its FX's property table gives them.
constexpr FxSetting speed(std::string_view field, std::string_view label, std::string_view section, double scale = 1,
                          std::string_view suffix = {}, double step = 1) {
  return when({T::speed_lines, field, label, section, kNone, kNone, scale, suffix, step}, kSpeedLinesShown);
}
constexpr FxSetting rain(std::string_view field, std::string_view label, std::string_view section, double scale = 1,
                         std::string_view suffix = {}, double step = 1) {
  return {T::rain_drops, field, label, section, kNone, kNone, scale, suffix, step};
}

// Card order follows each inspector; the first section is its page title. Ramps, the Source
// Remap curve, Speed Lines' guide objects and presets, and the
// simulations' Live controls and color maps stay in Attributes.
constexpr std::array kSettings{
    // Contour Lines
    FxSetting{T::contour_lines, "contour.source", "Source", "Contours", contour_names<core::ContourSource>(),
              kContourSourceLabels},
    FxSetting{T::contour_lines, "contour.start", "Starting Point", "Contours", contour_names<core::ContourStart>(),
              kContourStartLabels},
    FxSetting{T::contour_lines, "contour.distribution", "Distribution", "Contours",
              contour_names<core::ContourDistribution>(), kContourDistributionLabels},
    FxSetting{T::contour_lines, "contour.amount", "Amount", "Contours"},
    when({T::contour_lines, "contour.spacing", "Spacing", "Contours", kNone, kNone, 1, {}, .01, 3}, kContourSpacing),
    FxSetting{T::contour_lines, "contour.offset", "Offset", "Contours", kNone, kNone, 1, {}, .01, 3},
    FxSetting{T::contour_lines, "contour.thickness", "Thickness", "Contours", kNone, kNone, 1, {}, .1, 3},
    FxSetting{T::contour_lines, "contour.wrap_offset", "Wrap Offset", "Contours"},
    FxSetting{T::contour_lines, "contour.remove_input", "Remove Input", "Contours"},
    FxSetting{T::contour_lines, "contour.gradient", "Gradient Ramp", "Color"},
    when({T::contour_lines, "contour.color", "Color", "Color"}, kContourSolid),
    when({T::contour_lines, "ramp_interpolation", "Interpolation", "Color", core::kBlendColorSpaceNames,
          core::kBlendColorSpaceLabels},
         kContourRamp),
    when({T::contour_lines, "ramp_longest_hue_route", "Longest Hue Route", "Color"}, kContourRamp),
    when({T::contour_lines, "contour.ramp_repetitions", "Ramp Repetitions", "Color", kNone, kNone, 1, {}, .1, 3},
         kContourRamp),
    // SDF Blend
    FxSetting{T::sdf_blend, "sdf_blend.mode", "Mode", "Fusion", core::sdf_blend_mode_names,
              core::sdf_blend_mode_labels},
    FxSetting{T::sdf_blend, "sdf_blend.distance", "Distance", "Fusion"},
    FxSetting{T::sdf_blend, "sdf_blend.strength", "Blend Strength", "Fusion", kNone, kNone, 100, " %"},
    FxSetting{T::sdf_blend, "sdf_blend.color_blend", "Color Blend", "Color", kNone, kNone, 100, " %"},
    FxSetting{T::sdf_blend, "sdf_blend.color_space", "Interpolation", "Color", core::sdf_blend_color_space_names,
              core::sdf_blend_color_space_labels},
    FxSetting{T::sdf_blend, "sdf_blend.overlap", "Overlap", "Color", core::sdf_blend_overlap_names,
              core::sdf_blend_overlap_labels},
    // Seamless Blend
    FxSetting{T::seamless_blend, "seamless_blend.mode", "Mode", "Blend", core::seamless_blend_mode_names,
              core::seamless_blend_mode_labels},
    FxSetting{T::seamless_blend, "seamless_blend.object_detail", "Object Detail", "Blend", kNone, kNone, 100, " %", 1,
              1},
    when({T::seamless_blend, "seamless_blend.backdrop_texture", "Backdrop Texture", "Blend", kNone, kNone, 100, " %", 1,
          1},
         kSeamlessBlendShown),
    // Speed Lines
    speed("speed_lines.grow", "Grow", "Speed Lines", 100, " %"),
    speed("speed_lines.grow_stagger", "Stagger", "Speed Lines", 100, " %"),
    when({T::speed_lines, "speed_lines.grow_from", "Grow From", "Speed Lines", core::speed_lines_grow_from_names,
          core::speed_lines_grow_from_labels},
         kSpeedLinesShown),
    when({T::speed_lines, "speed_lines.layout", "Layout", "Speed Lines", core::speed_lines_layout_names,
          core::speed_lines_layout_labels},
         kSpeedLinesShown),
    when({T::speed_lines, "speed_lines.style", "Style", "Speed Lines", core::speed_lines_style_names,
          core::speed_lines_style_labels},
         kSpeedLinesShown),
    when({T::speed_lines, "speed_lines.placement", "Placement", "Speed Lines", core::speed_lines_placement_names,
          core::speed_lines_placement_labels},
         kSpeedLinesShown),
    when({T::speed_lines, "speed_lines.frame", "Frame", "Speed Lines", core::speed_lines_frame_names,
          core::speed_lines_frame_labels},
         kSpeedLinesShown),
    speed("speed_lines.band_width", "Band Width", "Speed Lines", 1, " px"),
    speed("speed_lines.center_x", "Center X", "Clear Zone", 1, " px"),
    speed("speed_lines.center_y", "Center Y", "Clear Zone", 1, " px"),
    speed("speed_lines.clear_width", "Clear Width", "Clear Zone", 1, " px"),
    speed("speed_lines.clear_height", "Clear Height", "Clear Zone", 1, " px"),
    speed("speed_lines.clear_roundness", "Roundness", "Clear Zone", 100, " %"),
    speed("speed_lines.clear_rotation", "Clear Rotation", "Clear Zone", 1, "°"),
    speed("speed_lines.edge_jitter", "Edge Jitter", "Clear Zone", 100, " %"),
    when({T::speed_lines, "speed_lines.count", "Count", "Lines"}, kSpeedLinesShown),
    speed("speed_lines.angle", "Angle", "Lines", 1, "°"),
    speed("speed_lines.angle_jitter", "Angle Jitter", "Lines", 1, "°"),
    speed("speed_lines.length", "Length", "Lines", 1, " px"),
    speed("speed_lines.length_random", "Length Random", "Lines", 100, " %"),
    speed("speed_lines.width", "Width", "Lines", 1, " px"),
    speed("speed_lines.width_random", "Width Random", "Lines", 100, " %"),
    speed("speed_lines.taper_start", "Taper Start", "Lines", 100, " %"),
    speed("speed_lines.taper_end", "Taper End", "Lines", 100, " %"),
    speed("speed_lines.taper_curve", "Taper Curve", "Lines", 1, {}, .05),
    speed("speed_lines.bend", "Bend", "Lines", 1, "°"),
    speed("speed_lines.spacing_random", "Spacing Random", "Spacing", 100, " %"),
    speed("speed_lines.bundling", "Bundling", "Spacing", 100, " %"),
    when({T::speed_lines, "speed_lines.bundle_size", "Bundle Size", "Spacing"}, kSpeedLinesShown),
    speed("speed_lines.softness", "Softness", "Edges", 1, " px"),
    speed("speed_lines.roughness", "Roughness", "Edges", 100, " %"),
    speed("speed_lines.roughness_scale", "Roughness Scale", "Edges", 1, " px"),
    when({T::speed_lines, "speed_lines.color", "Color", "Color"}, kSpeedLinesShown),
    when({T::speed_lines, "speed_lines.end_color", "End Color", "Color"}, kSpeedLinesShown),
    speed("speed_lines.gradient", "Gradient", "Color", 100, " %"),
    when({T::speed_lines, "speed_lines.paper_color", "Paper", "Color"}, kSpeedLinesShown),
    when({T::speed_lines, "speed_lines.sample_input_color", "Sample Input Color", "Color"}, kSpeedLinesShown),
    speed("speed_lines.line_opacity", "Line Opacity", "Color", 100, " %"),
    speed("speed_lines.opacity_random", "Opacity Random", "Color", 100, " %"),
    speed("speed_lines.fade_start", "Fade Start", "Color", 100, " %"),
    speed("speed_lines.fade_end", "Fade End", "Color", 100, " %"),
    speed("speed_lines.fill_start", "Fill Start", "Color", 100, " %"),
    speed("speed_lines.streaks", "Streaks", "Color", 100, " %"),
    speed("speed_lines.outline_width", "Paper Outline", "Color", 1, " px"),
    when({T::speed_lines, "speed_lines.boil_hold", "Boil Hold", "Animation"}, kSpeedLinesShown),
    speed("speed_lines.boil_amount", "Boil Amount", "Animation", 100, " %"),
    speed("speed_lines.travel", "Travel", "Animation", 1, " px/s"),
    when({T::speed_lines, "speed_lines.seed", "Seed", "Animation"}, kSpeedLinesShown),
    // Reaction Diffusion
    FxSetting{T::reaction_diffusion, "reaction_diffusion.mode", "Mode", "Reaction Diffusion",
              core::kReactionDiffusionModeNames, core::kReactionDiffusionModeLabels},
    FxSetting{T::reaction_diffusion, "reaction_diffusion.feed", "Feed", "Reaction Diffusion", kNone, kNone, 1, {}, .0001,
              5},
    FxSetting{T::reaction_diffusion, "reaction_diffusion.kill", "Kill", "Reaction Diffusion", kNone, kNone, 1, {}, .0001,
              5},
    FxSetting{T::reaction_diffusion, "reaction_diffusion.feed_b", "Feed B", "Reaction Diffusion", kNone, kNone, 1, {},
              .0001, 5},
    FxSetting{T::reaction_diffusion, "reaction_diffusion.kill_b", "Kill B", "Reaction Diffusion", kNone, kNone, 1, {},
              .0001, 5},
    FxSetting{T::reaction_diffusion, "reaction_diffusion.mix", "Pattern Mix", "Reaction Diffusion", kNone, kNone, 100,
              " %", 1, 1},
    FxSetting{T::reaction_diffusion, "reaction_diffusion.scale", "Scale", "Growth", kNone, kNone, 1, {}, .5},
    FxSetting{T::reaction_diffusion, "reaction_diffusion.speed", "Speed", "Growth", kNone, kNone, 1, {}, 10, 0},
    when({T::reaction_diffusion, "reaction_diffusion.spread", "Spread", "Growth", kNone, kNone, 1, {}, 1, 1},
         kReactionLive),
    when({T::reaction_diffusion, "reaction_diffusion.evolution", "Evolution", "Growth", kNone, kNone, 1, {}, 10, 0},
         kReactionTimeline),
    when({T::reaction_diffusion, "reaction_diffusion.frozen_playback", "When Frozen", "Growth",
          core::kReactionDiffusionFrozenNames, core::kReactionDiffusionFrozenLabels},
         kReactionFrozen),
    FxSetting{T::reaction_diffusion, "reaction_diffusion.seed", "Seed", "Growth", core::kReactionDiffusionSeedNames,
              core::kReactionDiffusionSeedLabels},
    FxSetting{T::reaction_diffusion, "reaction_diffusion.keep_source", "Keep Source", "Growth"},
    // Rain Drops: the page holds only the Preset button, so every row sits in a fold.
    rain("rain_drops.amount", "Rain Amount", "Rain", 1, " /s"),
    rain("rain_drops.drop_size", "Drop Size", "Rain", 1, " px"),
    rain("rain_drops.size_variation", "Size Variation", "Rain", 100, " %"),
    rain("rain_drops.max_size", "Max Size", "Rain", 1, " px"),
    rain("rain_drops.splatter", "Splatter", "Rain", 100, " %"),
    rain("rain_drops.mist", "Mist", "Rain", 100, " %"),
    rain("rain_drops.mist_size", "Mist Size", "Rain", 1, " px", .1),
    rain("rain_drops.condensation", "Condensation", "Condensation", 100, " %"),
    rain("rain_drops.fog_blur", "Fog Blur", "Condensation", 1, " px"),
    rain("rain_drops.condensation_size", "Condensation Size", "Condensation", 1, " px", .1),
    rain("rain_drops.regrow", "Regrow Time", "Condensation", 1, " s", .1),
    rain("rain_drops.gravity", "Gravity", "Forces", 1, " px/s²", 10),
    rain("rain_drops.gravity_angle", "Gravity Angle", "Forces", 1, "°"),
    rain("rain_drops.wind_strength", "Wind Strength", "Forces", 1, " px/s²", 10),
    rain("rain_drops.wind_direction", "Wind Direction", "Forces", 1, "°"),
    rain("rain_drops.gust", "Gust", "Forces", 100, " %"),
    rain("rain_drops.gust_speed", "Gust Speed", "Forces", 1, " Hz", .1),
    rain("rain_drops.slide_speed", "Slide Speed", "Motion", 100, " %"),
    rain("rain_drops.heavy_speed", "Heavy Speed", "Motion", 100, " %"),
    rain("rain_drops.split", "Split", "Motion", 100, " %"),
    rain("rain_drops.trail_merge", "Trail Merge", "Motion", 100, " %"),
    rain("rain_drops.stickiness", "Stickiness", "Motion", 100, " %"),
    rain("rain_drops.stutter", "Stutter", "Motion", 100, " %"),
    rain("rain_drops.wander", "Wander", "Motion", 100, " %"),
    rain("rain_drops.wander_scale", "Wander Scale", "Motion", 1, " px"),
    rain("rain_drops.attraction", "Attraction", "Merging", 100, " %"),
    rain("rain_drops.attraction_range", "Attraction Range", "Merging", 100, " %"),
    rain("rain_drops.neck", "Merge Neck", "Merging", 100, " %"),
    rain("rain_drops.jiggle", "Jiggle", "Merging", 100, " %"),
    rain("rain_drops.trail_width", "Trail Width", "Trails", 100, " %"),
    rain("rain_drops.trail_time", "Trail Time", "Trails", 1, " s", .1),
    rain("rain_drops.thinning", "Thinning", "Trails", 100, " %"),
    rain("rain_drops.trail_beads", "Trail Beads", "Trails", 100, " %"),
    rain("rain_drops.bead_spacing", "Bead Spacing", "Trails", 1, " px"),
    rain("rain_drops.bead_size", "Bead Size", "Trails", 100, " %"),
    rain("rain_drops.film", "Trail Film", "Trails", 100, " %"),
    rain("rain_drops.film_width", "Track Width", "Trails", 100, " %"),
    rain("rain_drops.film_fade", "Film Fade", "Trails", 1, " s", .1),
    rain("rain_drops.evaporation", "Evaporation", "Trails", 1, " px/s", .01),
    rain("rain_drops.stretch", "Stretch", "Shape", 100, " %"),
    rain("rain_drops.irregularity", "Irregularity", "Shape", 100, " %"),
    rain("rain_drops.height", "Height", "Height", 100, " %"),
    rain("rain_drops.flatten", "Flatten", "Height", 100, " %"),
    rain("rain_drops.roundness", "Roundness", "Height", 100, " %"),
    rain("rain_drops.pre_roll", "Pre-Roll", "Simulation", 1, " s", .1),
    FxSetting{T::rain_drops, "rain_drops.max_drops", "Max Drops", "Simulation"},
    FxSetting{T::rain_drops, "rain_drops.seed", "Seed", "Simulation"},
    // Lenia
    FxSetting{T::lenia, "lenia.mode", "Mode", "Lenia", core::kReactionDiffusionModeNames,
              core::kReactionDiffusionModeLabels},
    FxSetting{T::lenia, "lenia.wrap_edges", "Wrap Edges", "Lenia"},
    FxSetting{T::lenia, "lenia.growth_center", "Growth Center", "Lenia", kNone, kNone, 1, {}, .001, 4},
    FxSetting{T::lenia, "lenia.growth_width", "Growth Width", "Lenia", kNone, kNone, 1, {}, .0005, 4},
    FxSetting{T::lenia, "lenia.time_resolution", "Time Resolution", "Lenia", kNone, kNone, 1, {}, .5, 1},
    FxSetting{T::lenia, "lenia.rings", "Rings", "Lenia"},
    FxSetting{T::lenia, "lenia.ring_1", "Ring 1 Height", "Lenia", kNone, kNone, 100, " %", 1, 1},
    when({T::lenia, "lenia.ring_2", "Ring 2 Height", "Lenia", kNone, kNone, 100, " %", 1, 1}, kLeniaRing2),
    when({T::lenia, "lenia.ring_3", "Ring 3 Height", "Lenia", kNone, kNone, 100, " %", 1, 1}, kLeniaRing3),
    FxSetting{T::lenia, "lenia.scale", "Scale", "Growth", kNone, kNone, 1, {}, .5},
    FxSetting{T::lenia, "lenia.speed", "Speed", "Growth", kNone, kNone, 1, {}, 1, 0},
    when({T::lenia, "lenia.spread", "Spread", "Growth", kNone, kNone, 1, {}, 1, 1}, kLeniaSpread),
    when({T::lenia, "lenia.evolution", "Evolution", "Growth", kNone, kNone, 1, {}, 10, 0}, kLeniaTimeline),
    when({T::lenia, "lenia.frozen_playback", "When Frozen", "Growth", core::kReactionDiffusionFrozenNames,
          core::kReactionDiffusionFrozenLabels},
         kLeniaFrozen),
    FxSetting{T::lenia, "lenia.seed", "Seed", "Growth", core::kLeniaSeedNames, core::kLeniaSeedLabels},
    FxSetting{T::lenia, "lenia.keep_source", "Keep Source", "Growth"},
    FxSetting{T::lenia, "lenia.seed_density", "Seed Density", "Growth", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::lenia, "lenia.seed_variation", "Seed Variation", "Growth"},
    FxSetting{T::lenia, "lenia.habitat", "Habitat", "Fields", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::lenia, "lenia.kill", "Kill", "Fields", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::lenia, "lenia.inject", "Inject", "Fields", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::lenia, "lenia.crowding", "Crowding", "Fields", kNone, kNone, 1, {}, .5, 1},
    FxSetting{T::lenia, "lenia.crowding_radius", "Crowding Radius", "Fields", kNone, kNone, 1, {}, .1, 1},
    FxSetting{T::lenia, "lenia.flow_shape", "Flow Shape", "Flow", core::kSimulationFlowShapeNames,
              core::kSimulationFlowShapeLabels},
    FxSetting{T::lenia, "lenia.flow_strength", "Flow Strength", "Flow", kNone, kNone, 1, {}, 1, 1},
    FxSetting{T::lenia, "lenia.flow_angle", "Flow Angle", "Flow", kNone, kNone, 1, "°", 1, 1},
    FxSetting{T::lenia, "lenia.display", "Display", "Display", core::kLeniaDisplayNames, core::kLeniaDisplayLabels},
    FxSetting{T::lenia, "lenia.range_start", "Range Start", "Display", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::lenia, "lenia.range_end", "Range End", "Display", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::lenia, "lenia.gamma", "Gamma", "Display", kNone, kNone, 1, {}, .01},
    FxSetting{T::lenia, "lenia.alpha", "Alpha", "Display", core::kLeniaAlphaNames, core::kLeniaAlphaLabels},
    FxSetting{T::lenia, "lenia.source_colors", "Source Colors", "Display"},
    // Remove Small Details
    FxSetting{T::remove_small_details, "remove_small_details.mode", "Mode", "Small Detail Cleanup",
              core::remove_small_details_mode_names, core::remove_small_details_mode_labels},
    when({T::remove_small_details, "remove_small_details.target", "Mask Target", "Small Detail Cleanup",
          core::remove_small_details_target_names, core::remove_small_details_target_labels},
         kRemoveSmallDetailsShown),
    when({T::remove_small_details, "remove_small_details.selection", "Color Selection", "Small Detail Cleanup",
          core::remove_small_details_selection_names, core::remove_small_details_selection_labels},
         kRemoveSmallDetailsShown),
    FxSetting{T::remove_small_details, "remove_small_details.maximum_area", "Maximum Area", "Small Detail Cleanup"},
    when({T::remove_small_details, "remove_small_details.threshold", "Mask Threshold", "Small Detail Cleanup", kNone,
          kNone, 100, " %"},
         kRemoveSmallDetailsShown),
    when({T::remove_small_details, "remove_small_details.color_tolerance", "Color Tolerance", "Small Detail Cleanup",
          kNone, kNone, 100, " %"},
         kRemoveSmallDetailsShown),
    when({T::remove_small_details, "remove_small_details.target_color", "Target Color", "Small Detail Cleanup"},
         kRemoveSmallDetailsShown),
    // Edge Smoothing: Mode always shows (the predicate is for its settings).
    FxSetting{T::edge_smoothing, "edge_smoothing.mode", "Mode", "Smoothing", core::edge_smoothing_mode_names,
              core::edge_smoothing_mode_labels},
    when({T::edge_smoothing, "edge_smoothing.amount", "Amount", "Smoothing", kNone, kNone, 100, " %"},
         kEdgeSmoothingShown),
    when({T::edge_smoothing, "edge_smoothing.threshold", "Edge Threshold", "Smoothing", kNone, kNone, 100, " %"},
         kEdgeSmoothingShown),
    when({T::edge_smoothing, "edge_smoothing.smoothness", "Smoothness", "Smoothing", kNone, kNone, 100, " %"},
         kEdgeSmoothingShown),
    when({T::edge_smoothing, "edge_smoothing.pixel_size", "Pixel Size", "Smoothing", kNone, kNone, 1, " px"},
         kEdgeSmoothingShown),
    when({T::edge_smoothing, "edge_smoothing.gamma", "Blend Gamma", "Advanced", kNone, kNone, 100, " %"},
         kEdgeSmoothingShown),
    when({T::edge_smoothing, "edge_smoothing.temporal_stability", "Temporal Stability", "Advanced", kNone, kNone, 100,
          " %"},
         kEdgeSmoothingShown),
    when({T::edge_smoothing, "edge_smoothing.diffusion_time", "Diffusion Time", "Advanced"}, kEdgeSmoothingShown),
    when({T::edge_smoothing, "edge_smoothing.noise_scale", "Noise Scale", "Advanced", kNone, kNone, 1, " px"},
         kEdgeSmoothingShown),
    when({T::edge_smoothing, "edge_smoothing.integration_scale", "Integration Scale", "Advanced", kNone, kNone, 1,
          " px"},
         kEdgeSmoothingShown),
    when({T::edge_smoothing, "edge_smoothing.coherence", "Coherence", "Advanced", kNone, kNone, 100, " %"},
         kEdgeSmoothingShown),
};
}  // namespace

std::span<const NodeGraphFxSetting> node_graph_fx_generate_settings() {
  return kSettings;
}
}  // namespace vecto::ui::windows
