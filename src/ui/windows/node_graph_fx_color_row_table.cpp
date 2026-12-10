#include "node_graph_fx_color_row_table.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/auto_gain.hpp"
#include "vecto/core/blend_color_space.hpp"
#include "vecto/core/channel_shuffle.hpp"
#include "vecto/core/color_simplify.hpp"
#include "vecto/core/delta_keyer.hpp"
#include "vecto/core/dither_filter.hpp"
#include "vecto/core/gradient_map.hpp"
#include "vecto/core/light_wrap.hpp"
#include "vecto/core/refine_matte.hpp"
#include "vecto/core/tone.hpp"

#include <array>
#include <cstddef>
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
constexpr auto kAutoGainSaturation = [](const core::EffectEntry& effect, std::string_view) {
  return effect.auto_gain.mode == core::AutoGainMode::saturation;
};
constexpr auto kAutoGainNeutrals = [](const core::EffectEntry& effect, std::string_view) {
  return effect.auto_gain.mode == core::AutoGainMode::saturation && effect.auto_gain.protect_neutrals;
};
constexpr auto kAutoGainLocal = [](const core::EffectEntry& effect, std::string_view) {
  return effect.auto_gain.local_adaptation;
};
constexpr auto kAutoGainReference = [](const core::EffectEntry& effect, std::string_view) {
  return effect.auto_gain.use_reference_frame;
};
constexpr bool dither_is(const core::EffectEntry& effect, core::DitherMethod method) {
  return effect.dither.method == method;
}
constexpr auto kDitherLevels = [](const core::EffectEntry& effect, std::string_view) {
  return effect.dither.color_mode == core::DitherColorMode::levels;
};
constexpr auto kDitherBayer = [](const core::EffectEntry& effect, std::string_view) {
  return dither_is(effect, core::DitherMethod::bayer);
};
constexpr auto kDitherCustom = [](const core::EffectEntry& effect, std::string_view) {
  return dither_is(effect, core::DitherMethod::custom_pattern);
};
constexpr auto kDitherOrdered = [](const core::EffectEntry& effect, std::string_view) {
  return dither_is(effect, core::DitherMethod::bayer) || dither_is(effect, core::DitherMethod::custom_pattern);
};
constexpr auto kDitherAtkinson = [](const core::EffectEntry& effect, std::string_view) {
  return dither_is(effect, core::DitherMethod::atkinson);
};
constexpr auto kDitherFloyd = [](const core::EffectEntry& effect, std::string_view) {
  return dither_is(effect, core::DitherMethod::floyd_steinberg);
};
constexpr auto kDitherNoise = [](const core::EffectEntry& effect, std::string_view) {
  return dither_is(effect, core::DitherMethod::blue_noise) || dither_is(effect, core::DitherMethod::random_noise);
};
// Color Palette and Tone's Shade Map show their used slots only.
template <std::size_t I>
constexpr bool palette_slot(const core::EffectEntry& effect, std::string_view) {
  return effect.palette.count > I;
}
template <std::size_t I>
constexpr bool tone_pair(const core::EffectEntry& effect, std::string_view) {
  return effect.tone.shade_pairs > I;
}
constexpr auto kToneAnyPair = [](const core::EffectEntry& effect, std::string_view) {
  return effect.tone.shade_pairs > 0;
};
constexpr auto kToneSource = [](const core::EffectEntry& effect, std::string_view) {
  return effect.tone.matte == core::ToneMatte::source;
};
constexpr auto kToneLight = [](const core::EffectEntry& effect, std::string_view) {
  return effect.tone.matte == core::ToneMatte::light_direction;
};
constexpr auto kTonePoint = [](const core::EffectEntry& effect, std::string_view) {
  return effect.tone.matte == core::ToneMatte::light_direction && effect.tone.direction == core::ToneLightDirection::toward_point;
};
constexpr auto kToneAngle = [](const core::EffectEntry& effect, std::string_view) {
  return effect.tone.matte == core::ToneMatte::light_direction && effect.tone.direction == core::ToneLightDirection::angle;
};
constexpr auto kGradientMapPosition = [](const core::EffectEntry& effect, std::string_view) {
  return effect.gradient_map.source == core::GradientMapSource::position;
};
bool color_simplify_shown(const core::EffectEntry& effect, std::string_view field) {
  return core::color_simplify_parameter_applies(effect.color_simplify, field);
}
// The inspector disables Spill Reference while Use Key Reference is on; a card hides it.
constexpr auto kKeyerOwnSpillReference = [](const core::EffectEntry& effect, std::string_view) {
  return !effect.delta_keyer.lock_balance;
};
constexpr auto kWrapNotSolid = [](const core::EffectEntry& effect, std::string_view) {
  return effect.light_wrap.source != core::LightWrapSource::solid_color;
};
constexpr auto kWrapObject = [](const core::EffectEntry& effect, std::string_view) {
  return effect.light_wrap.source == core::LightWrapSource::object;
};
constexpr auto kWrapPoint = [](const core::EffectEntry& effect, std::string_view) {
  return effect.light_wrap.direction == core::LightWrapDirection::toward_point;
};
constexpr auto kWrapAngle = [](const core::EffectEntry& effect, std::string_view) {
  return effect.light_wrap.direction == core::LightWrapDirection::angle;
};
constexpr auto kWrapDirected = [](const core::EffectEntry& effect, std::string_view) {
  return effect.light_wrap.direction != core::LightWrapDirection::all_edges;
};
constexpr auto kWrapBand = [](const core::EffectEntry& effect, std::string_view) {
  return effect.light_wrap.direction != core::LightWrapDirection::all_edges &&
      effect.light_wrap.shape == core::LightWrapShape::edge_band;
};

constexpr std::array<std::string_view, 2> kAutoGainModeNames{"luminosity", "saturation"};
constexpr std::array<std::string_view, 2> kAutoGainModeLabels{"Luminosity", "Saturation"};
constexpr std::array<std::string_view, 6> kDitherMethodLabels{"Bayer", "Atkinson", "Floyd–Steinberg", "Blue Noise",
                                                              "Random Noise", "Custom Pattern"};
constexpr std::array<std::string_view, 3> kDitherColorModeLabels{"Levels", "Palette", "Monochrome"};
constexpr std::array<std::string_view, 3> kDitherMatrixLabels{"2×2", "4×4", "8×8"};
constexpr std::array<std::string_view, 6> kDitherPatternLabels{"Checker", "Diagonal", "Crosshatch",
                                                               "Dots", "Lines", "Clustered Pixels"};
constexpr std::array<std::string_view, 2> kDitherSpaceLabels{"Layer", "Screen"};
constexpr std::array<std::string_view, 2> kDitherAnimationLabels{"Stable", "Evolving"};
constexpr std::array<std::string_view, 7> kKeyerViewLabels{"Final", "Matte", "Pre Matte", "Status", "Tuning Ranges",
                                                           "Intermediate", "Spill"};
constexpr std::array<std::string_view, 4> kKeyerScreenLabels{"Automatic", "Green", "Blue", "Red"};
constexpr std::array<std::string_view, 5> kKeyerSpillLabels{"None", "Rare", "Medium", "Strong", "Extreme"};
constexpr std::array<std::string_view, 4> kKeyerReplaceLabels{"Recovered", "Source", "Solid Color",
                                                              "Color with Shading"};
constexpr std::array<std::string_view, 4> kKeyerAlphaLabels{"Multiply", "Ignore", "Add", "Subtract"};

// Card order follows each inspector; the first section is its page title. Labels too long
// beside a value are shortened, "/" in a section name reads "and" (it would nest), and the
// Delta Keyer's tabs are sections. Curves, ramps, histograms, object pickers, presets and
// buttons stay in Attributes; the card shows Color Palette's first 16 colors.
const std::array kSettings{
    // Auto Gain
    FxSetting{T::auto_gain, "auto_gain.mode", "Mode", "Range", kAutoGainModeNames, kAutoGainModeLabels},
    FxSetting{T::auto_gain, "auto_gain.output_low", "Output Low", "Range", kNone, kNone, 100, " %"},
    FxSetting{T::auto_gain, "auto_gain.output_high", "Output High", "Range", kNone, kNone, 100, " %"},
    FxSetting{T::auto_gain, "auto_gain.trim_low", "Low Trim", "Range", kNone, kNone, 100, " %"},
    FxSetting{T::auto_gain, "auto_gain.trim_high", "High Trim", "Range", kNone, kNone, 100, " %"},
    FxSetting{T::auto_gain, "auto_gain.midtone", "Midtone", "Range", kNone, kNone, 100, " %"},
    when({T::auto_gain, "auto_gain.protect_neutrals", "Protect Neutrals", "Adaptation"}, kAutoGainSaturation),
    when({T::auto_gain, "auto_gain.neutral_threshold", "Neutral Threshold", "Adaptation", kNone, kNone, 100, " %"},
         kAutoGainNeutrals),
    FxSetting{T::auto_gain, "auto_gain.local_adaptation", "Local Adaptation", "Adaptation"},
    when({T::auto_gain, "auto_gain.radius", "Radius", "Adaptation"}, kAutoGainLocal),
    FxSetting{T::auto_gain, "auto_gain.use_reference_frame", "Use Reference", "Adaptation"},
    when({T::auto_gain, "auto_gain.reference_frame", "Reference Frame", "Adaptation"}, kAutoGainReference),
    // Dither
    FxSetting{T::dither, "dither.method", "Method", "Dither", core::dither_enum_names<core::DitherMethod>,
              kDitherMethodLabels},
    FxSetting{T::dither, "dither.color_mode", "Color Mode", "Dither", core::dither_enum_names<core::DitherColorMode>,
              kDitherColorModeLabels},
    when({T::dither, "dither.levels", "Levels", "Dither"}, kDitherLevels),
    when({T::dither, "dither.matrix", "Matrix Size", "Dither", core::dither_enum_names<core::DitherMatrix>,
          kDitherMatrixLabels},
         kDitherBayer),
    when({T::dither, "dither.pattern", "Pattern", "Dither", core::dither_enum_names<core::DitherPattern>,
          kDitherPatternLabels},
         kDitherCustom),
    FxSetting{T::dither, "dither.amount", "Amount", "Dither", kNone, kNone, 100, " %"},
    FxSetting{T::dither, "dither.space", "Pattern Space", "Mapping", core::dither_enum_names<core::DitherSpace>,
              kDitherSpaceLabels},
    FxSetting{T::dither, "dither.scale", "Scale", "Mapping", kNone, kNone, 1, {}, .1},
    when({T::dither, "dither.rotation", "Rotation", "Mapping"}, kDitherCustom),
    when({T::dither, "dither.offset_x", "Offset X", "Mapping"}, kDitherOrdered),
    when({T::dither, "dither.offset_y", "Offset Y", "Mapping"}, kDitherOrdered),
    when({T::dither, "dither.invert", "Invert Pattern", "Mapping"}, kDitherOrdered),
    when({T::dither, "dither.contrast", "Contrast", "Advanced", kNone, kNone, 1, {}, .05}, kDitherAtkinson),
    when({T::dither, "dither.diffusion", "Diffusion", "Advanced", kNone, kNone, 1, {}, .05}, kDitherFloyd),
    when({T::dither, "dither.seed", "Seed", "Advanced"}, kDitherNoise),
    when({T::dither, "dither.animation", "Animation", "Advanced", core::dither_enum_names<core::DitherAnimation>,
          kDitherAnimationLabels},
         kDitherNoise),
    // Color Palette
    FxSetting{T::color_palette, "palette.count", "Colors", "Palette"},
    when({T::color_palette, "palette.color0", "Color 1", "Palette"}, palette_slot<0>),
    when({T::color_palette, "palette.color1", "Color 2", "Palette"}, palette_slot<1>),
    when({T::color_palette, "palette.color2", "Color 3", "Palette"}, palette_slot<2>),
    when({T::color_palette, "palette.color3", "Color 4", "Palette"}, palette_slot<3>),
    when({T::color_palette, "palette.color4", "Color 5", "Palette"}, palette_slot<4>),
    when({T::color_palette, "palette.color5", "Color 6", "Palette"}, palette_slot<5>),
    when({T::color_palette, "palette.color6", "Color 7", "Palette"}, palette_slot<6>),
    when({T::color_palette, "palette.color7", "Color 8", "Palette"}, palette_slot<7>),
    when({T::color_palette, "palette.color8", "Color 9", "Palette"}, palette_slot<8>),
    when({T::color_palette, "palette.color9", "Color 10", "Palette"}, palette_slot<9>),
    when({T::color_palette, "palette.color10", "Color 11", "Palette"}, palette_slot<10>),
    when({T::color_palette, "palette.color11", "Color 12", "Palette"}, palette_slot<11>),
    when({T::color_palette, "palette.color12", "Color 13", "Palette"}, palette_slot<12>),
    when({T::color_palette, "palette.color13", "Color 14", "Palette"}, palette_slot<13>),
    when({T::color_palette, "palette.color14", "Color 15", "Palette"}, palette_slot<14>),
    when({T::color_palette, "palette.color15", "Color 16", "Palette"}, palette_slot<15>),
    // Channel Shuffle
    FxSetting{T::channel_shuffle, "channel_shuffle.operation", "Operation", "Channel Routing",
              core::channel_shuffle_enum_names<core::ChannelShuffleOperation>, core::channel_shuffle_operation_labels},
    FxSetting{T::channel_shuffle, "channel_shuffle.red_source", "Red Source", "Channel Routing",
              core::channel_shuffle_enum_names<core::ChannelShuffleSource>, core::channel_shuffle_source_labels},
    FxSetting{T::channel_shuffle, "channel_shuffle.red_amount", "Red Amount", "Channel Routing", kNone, kNone, 100, " %",
              1, 1},
    FxSetting{T::channel_shuffle, "channel_shuffle.green_source", "Green Source", "Channel Routing",
              core::channel_shuffle_enum_names<core::ChannelShuffleSource>, core::channel_shuffle_source_labels},
    FxSetting{T::channel_shuffle, "channel_shuffle.green_amount", "Green Amount", "Channel Routing", kNone, kNone, 100,
              " %", 1, 1},
    FxSetting{T::channel_shuffle, "channel_shuffle.blue_source", "Blue Source", "Channel Routing",
              core::channel_shuffle_enum_names<core::ChannelShuffleSource>, core::channel_shuffle_source_labels},
    FxSetting{T::channel_shuffle, "channel_shuffle.blue_amount", "Blue Amount", "Channel Routing", kNone, kNone, 100,
              " %", 1, 1},
    FxSetting{T::channel_shuffle, "channel_shuffle.alpha_source", "Alpha Source", "Channel Routing",
              core::channel_shuffle_enum_names<core::ChannelShuffleSource>, core::channel_shuffle_source_labels},
    FxSetting{T::channel_shuffle, "channel_shuffle.alpha_amount", "Alpha Amount", "Channel Routing", kNone, kNone, 100,
              " %", 1, 1},
    // Unmultiply
    FxSetting{T::unmultiply, "unmultiply_color", "Remove Color", "Remove Background"},
    // Gradient Map
    FxSetting{T::gradient_map, "gradient_map.source", "Source", "Mapping", core::kGradientMapSourceNames,
              core::kGradientMapSourceLabels},
    when({T::gradient_map, "gradient_map.position", "Position", "Mapping", kNone, kNone, 100, " %", 1, 1},
         kGradientMapPosition),
    FxSetting{T::gradient_map, "gradient_map.strength", "Strength", "Mapping", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::gradient_map, "gradient_map.color_space", "Color Space", "Gradient", core::kBlendColorSpaceNames,
              core::kBlendColorSpaceLabels},
    // Tone
    FxSetting{T::tone, "tone.mode", "Mode", "Tone", core::tone_mode_names, core::tone_mode_labels},
    FxSetting{T::tone, "tone.amount", "Amount", "Tone", kNone, kNone, 100, " %"},
    FxSetting{T::tone, "tone.color_mode", "Color Mode", "Tone", core::tone_color_mode_names,
              core::tone_color_mode_labels},
    FxSetting{T::tone, "tone.color", "Color", "Tone"},
    FxSetting{T::tone, "tone.hue_shift", "Hue Shift", "Tone", kNone, kNone, 1, "°"},
    FxSetting{T::tone, "tone.saturation", "Saturation", "Tone", kNone, kNone, 100, " %"},
    FxSetting{T::tone, "tone.lightness", "Lightness", "Tone", kNone, kNone, 100, " %"},
    FxSetting{T::tone, "tone.line_protection", "Protect Lines", "Tone", kNone, kNone, 100, " %"},
    FxSetting{T::tone, "tone.matte", "Matte", "Matte", core::tone_matte_names, core::tone_matte_labels},
    when(node_graph_fx_source(T::tone, "tone.matte_source", "Matte Source", "Matte", &core::EffectProperties::tone_matte_source,
                              "None"), kToneSource),
    when({T::tone, "tone.channel", "Channel", "Matte", core::tone_channel_names, core::tone_channel_labels},
         kToneSource),
    when({T::tone, "tone.invert_matte", "Invert Matte", "Matte"}, kToneSource),
    when({T::tone, "tone.expand", "Expand", "Matte", kNone, kNone, 1, " px"}, kToneSource),
    when({T::tone, "tone.direction", "Direction", "Matte", core::tone_direction_names, core::tone_direction_labels},
         kToneLight),
    when({T::tone, "tone.angle", "Angle", "Matte", kNone, kNone, 1, "°"}, kToneAngle),
    when({T::tone, "tone.depth", "Depth", "Matte", kNone, kNone, 1, " px"}, kToneLight),
    when(node_graph_fx_source(T::tone, "tone.light_point", "Light Point", "Matte", &core::EffectProperties::tone_light_point,
                              "None"), kTonePoint),
    FxSetting{T::tone, "tone.softness", "Softness", "Matte", kNone, kNone, 1, " px"},
    FxSetting{T::tone, "tone.shade_pairs", "Pairs", "Shade Map"},
    when({T::tone, "tone.map_tolerance", "Tolerance", "Shade Map", kNone, kNone, 100, " %"}, kToneAnyPair),
    when({T::tone, "tone.base_color0", "Paint 1", "Shade Map"}, tone_pair<0>),
    when({T::tone, "tone.shade_color0", "Shade 1", "Shade Map"}, tone_pair<0>),
    when({T::tone, "tone.base_color1", "Paint 2", "Shade Map"}, tone_pair<1>),
    when({T::tone, "tone.shade_color1", "Shade 2", "Shade Map"}, tone_pair<1>),
    when({T::tone, "tone.base_color2", "Paint 3", "Shade Map"}, tone_pair<2>),
    when({T::tone, "tone.shade_color2", "Shade 3", "Shade Map"}, tone_pair<2>),
    when({T::tone, "tone.base_color3", "Paint 4", "Shade Map"}, tone_pair<3>),
    when({T::tone, "tone.shade_color3", "Shade 4", "Shade Map"}, tone_pair<3>),
    when({T::tone, "tone.base_color4", "Paint 5", "Shade Map"}, tone_pair<4>),
    when({T::tone, "tone.shade_color4", "Shade 5", "Shade Map"}, tone_pair<4>),
    when({T::tone, "tone.base_color5", "Paint 6", "Shade Map"}, tone_pair<5>),
    when({T::tone, "tone.shade_color5", "Shade 6", "Shade Map"}, tone_pair<5>),
    when({T::tone, "tone.base_color6", "Paint 7", "Shade Map"}, tone_pair<6>),
    when({T::tone, "tone.shade_color6", "Shade 7", "Shade Map"}, tone_pair<6>),
    when({T::tone, "tone.base_color7", "Paint 8", "Shade Map"}, tone_pair<7>),
    when({T::tone, "tone.shade_color7", "Shade 8", "Shade Map"}, tone_pair<7>),
    // Color Simplify
    FxSetting{T::color_simplify, "color_simplify.mode", "Mode", "Simplification", core::color_simplify_mode_names,
              core::color_simplify_mode_labels},
    FxSetting{T::color_simplify, "color_simplify.radius", "Detail Radius", "Simplification"},
    FxSetting{T::color_simplify, "color_simplify.color_tolerance", "Color Similarity", "Simplification", kNone, kNone,
              100, " %"},
    FxSetting{T::color_simplify, "color_simplify.lightness", "Lightness Weight", "Simplification", kNone, kNone, 100,
              " %"},
    FxSetting{T::color_simplify, "color_simplify.chroma", "Chroma Weight", "Simplification", kNone, kNone, 100, " %"},
    FxSetting{T::color_simplify, "color_simplify.edge_protection", "Edge Protection", "Simplification", kNone, kNone,
              100, " %"},
    FxSetting{T::color_simplify, "color_simplify.output", "Output", "Regions and Output",
              core::color_simplify_output_names, core::color_simplify_output_labels},
    when({T::color_simplify, "color_simplify.merge_tolerance", "Merge Similarity", "Regions and Output", kNone, kNone,
          100, " %"},
         color_simplify_shown),
    when({T::color_simplify, "color_simplify.minimum_region_size", "Min Region Size", "Regions and Output"},
         color_simplify_shown),
    when({T::color_simplify, "color_simplify.outline_width", "Outline Width", "Regions and Output"},
         color_simplify_shown),
    when({T::color_simplify, "color_simplify.outline_color", "Outline Color", "Regions and Output"},
         color_simplify_shown),
    FxSetting{T::color_simplify, "color_simplify.temporal_stability", "Temporal Stability", "Advanced", kNone, kNone,
              100, " %"},
    // Delta Keyer
    FxSetting{T::delta_keyer, "delta_keyer.view", "View", "Key", core::keyer_enum_names<core::KeyerView>,
              kKeyerViewLabels},
    FxSetting{T::delta_keyer, "delta_keyer.screen_color", "Screen Color", "Key"},
    FxSetting{T::delta_keyer, "delta_keyer.screen", "Screen", "Key", core::keyer_enum_names<core::KeyerScreen>,
              kKeyerScreenLabels},
    FxSetting{T::delta_keyer, "delta_keyer.gain", "Gain", "Key", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.balance", "Balance", "Key", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.pre_blur", "Pre-blur", "Key"},
    node_graph_fx_source(T::delta_keyer, "delta_keyer.clean_plate", "Clean Plate", "Key",
                         &core::EffectProperties::keyer_clean_plate, "Screen Color"),
    FxSetting{T::delta_keyer, "delta_keyer.clean_plate_mix", "Clean Plate Mix", "Key", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.key_reference", "Key Reference", "Key"},
    FxSetting{T::delta_keyer, "delta_keyer.pre_matte", "Enable Pre Matte", "Pre Matte"},
    FxSetting{T::delta_keyer, "delta_keyer.pre_threshold", "Color Range", "Pre Matte", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.pre_softness", "Soft Range", "Pre Matte", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.pre_erode", "Erode / Dilate", "Pre Matte"},
    FxSetting{T::delta_keyer, "delta_keyer.pre_blur_radius", "Blur", "Pre Matte"},
    FxSetting{T::delta_keyer, "delta_keyer.black_clip", "Black Clip", "Matte", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.white_clip", "White Clip", "Matte", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.matte_gamma", "Gamma", "Matte"},
    FxSetting{T::delta_keyer, "delta_keyer.erode_dilate", "Erode / Dilate", "Matte"},
    FxSetting{T::delta_keyer, "delta_keyer.matte_blur", "Blur", "Matte"},
    FxSetting{T::delta_keyer, "delta_keyer.restore_fringe", "Restore Fringe", "Matte", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.clean_foreground", "Clean Foreground", "Matte", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.clean_background", "Clean Background", "Matte", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.spill", "Despill", "Fringe", core::keyer_enum_names<core::KeyerSpill>, kKeyerSpillLabels},
    FxSetting{T::delta_keyer, "delta_keyer.spill_strength", "Spill Amount", "Fringe", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.spill_balance", "Spill Balance", "Fringe", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.spill_luma", "Luminance Recovery", "Fringe", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.edge_mix", "Edge Recovery", "Fringe", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.fringe_size", "Fringe Size", "Fringe"},
    FxSetting{T::delta_keyer, "delta_keyer.fringe_gamma", "Fringe Gamma", "Fringe"},
    FxSetting{T::delta_keyer, "delta_keyer.lock_balance", "Use Key Reference", "Fringe"},
    when({T::delta_keyer, "delta_keyer.spill_reference", "Spill Reference", "Fringe"}, kKeyerOwnSpillReference),
    FxSetting{T::delta_keyer, "delta_keyer.replace", "Edge Color", "Fringe", core::keyer_enum_names<core::KeyerReplace>,
              kKeyerReplaceLabels},
    FxSetting{T::delta_keyer, "delta_keyer.edge_color", "Replacement", "Fringe"},
    FxSetting{T::delta_keyer, "delta_keyer.lock_tuning", "Use Key Tuning", "Tuning"},
    FxSetting{T::delta_keyer, "delta_keyer.key_shadows", "Shadow Key", "Tuning", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.spill_shadows", "Shadow Spill", "Tuning", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.key_midtones", "Midtone Key", "Tuning", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.spill_midtones", "Midtone Spill", "Tuning", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.key_highlights", "Highlight Key", "Tuning", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.spill_highlights", "Highlight Spill", "Tuning", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.range_low", "Shadow Boundary", "Tuning", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.range_high", "Highlight Boundary", "Tuning", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.range_softness", "Range Softness", "Tuning", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::delta_keyer, "delta_keyer.source_alpha", "Source Alpha", "Masks", core::keyer_enum_names<core::KeyerAlpha>,
              kKeyerAlphaLabels},
    node_graph_fx_source(T::delta_keyer, "delta_keyer.solid_source", "Solid Matte", "Masks",
                         &core::EffectProperties::keyer_solid_source, "None"),
    FxSetting{T::delta_keyer, "delta_keyer.invert_solid", "Invert Solid", "Masks"},
    FxSetting{T::delta_keyer, "delta_keyer.solid_luminance", "Solid Luminance", "Masks"},
    node_graph_fx_source(T::delta_keyer, "delta_keyer.garbage_source", "Garbage Matte", "Masks",
                         &core::EffectProperties::keyer_garbage_source, "None"),
    FxSetting{T::delta_keyer, "delta_keyer.invert_garbage", "Invert Garbage", "Masks"},
    FxSetting{T::delta_keyer, "delta_keyer.garbage_luminance", "Garbage Luminance", "Masks"},
    // Refine Matte
    node_graph_fx_source(T::refine_matte, "refine_matte.keep_source", "Keep", "Hints",
                         &core::EffectProperties::refine_matte_keep, "None"),
    FxSetting{T::refine_matte, "refine_matte.keep_luminance", "Keep Luminance", "Hints"},
    FxSetting{T::refine_matte, "refine_matte.invert_keep", "Invert Keep", "Hints"},
    node_graph_fx_source(T::refine_matte, "refine_matte.remove_source", "Remove", "Hints",
                         &core::EffectProperties::refine_matte_remove, "None"),
    FxSetting{T::refine_matte, "refine_matte.remove_luminance", "Remove Luminance", "Hints"},
    FxSetting{T::refine_matte, "refine_matte.invert_remove", "Invert Remove", "Hints"},
    FxSetting{T::refine_matte, "refine_matte.hints", "Hints", "Hints", core::refine_matte_hints_names,
              core::refine_matte_hints_labels},
    FxSetting{T::refine_matte, "refine_matte.view", "View", "Hints", core::refine_matte_view_names,
              core::refine_matte_view_labels},
    FxSetting{T::refine_matte, "refine_matte.edge_band", "Edge Band", "Refinement", kNone, kNone, 1, {}, 1, 1},
    FxSetting{T::refine_matte, "refine_matte.smoothness", "Smoothness", "Refinement", kNone, kNone, 100, " %", 1, 1},
    FxSetting{T::refine_matte, "refine_matte.decontaminate", "Decontaminate", "Refinement", kNone, kNone, 100, " %", 1,
              1},
    // Light Wrap
    FxSetting{T::light_wrap, "light_wrap.source", "Source", "Source", core::light_wrap_source_names,
              core::light_wrap_source_labels},
    when(node_graph_fx_source(T::light_wrap, "light_wrap.source_object", "Image / Object", "Source",
                              &core::EffectProperties::light_wrap_source, "None"), kWrapObject),
    when({T::light_wrap, "light_wrap.full_backdrop", "Full Backdrop", "Source"}, kWrapNotSolid),
    FxSetting{T::light_wrap, "light_wrap.width", "Width", "Wrap", kNone, kNone, 1, " px"},
    FxSetting{T::light_wrap, "light_wrap.intensity", "Intensity", "Wrap", kNone, kNone, 100, " %"},
    when({T::light_wrap, "light_wrap.softness", "Softness", "Wrap", kNone, kNone, 1, " px"}, kWrapNotSolid),
    when({T::light_wrap, "light_wrap.threshold", "Threshold", "Wrap", kNone, kNone, 100, " %"}, kWrapNotSolid),
    when({T::light_wrap, "light_wrap.threshold_softness", "Threshold Softness", "Wrap", kNone, kNone, 100, " %"},
         kWrapNotSolid),
    FxSetting{T::light_wrap, "light_wrap.tint", "Tint", "Color"},
    FxSetting{T::light_wrap, "light_wrap.saturation", "Saturation", "Color", kNone, kNone, 100, " %"},
    FxSetting{T::light_wrap, "light_wrap.line_protection", "Protect Lines", "Color", kNone, kNone, 100, " %"},
    FxSetting{T::light_wrap, "light_wrap.direction", "Direction", "Direction and Shape", core::light_wrap_direction_names,
              core::light_wrap_direction_labels},
    when(node_graph_fx_source(T::light_wrap, "light_wrap.point_object", "Light Point", "Direction and Shape",
                              &core::EffectProperties::light_wrap_point, "None (all edges)"), kWrapPoint),
    when({T::light_wrap, "light_wrap.angle", "Angle", "Direction and Shape", kNone, kNone, 1, "°"}, kWrapAngle),
    when({T::light_wrap, "light_wrap.shape", "Shape", "Direction and Shape", core::light_wrap_shape_names,
          core::light_wrap_shape_labels},
         kWrapDirected),
    when({T::light_wrap, "light_wrap.spread", "Spread", "Direction and Shape", kNone, kNone, 1, "°"}, kWrapBand),
    FxSetting{T::light_wrap, "light_wrap.bands", "Bands", "Direction and Shape"},
};
}  // namespace

std::span<const NodeGraphFxSetting> node_graph_fx_color_settings() {
  return kSettings;
}
}  // namespace vecto::ui::windows
