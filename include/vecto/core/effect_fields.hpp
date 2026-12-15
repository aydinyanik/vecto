#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/fx_repeat.hpp"
#include "vecto/core/graph_effects.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
// FX fields sample spatial positions, never pretend pixels are generated members.
inline bool spatial_effect_field(FieldKind kind) noexcept {
  // Data Source Fields read clones by their order (route A, data-sources.md 9.1); FX have none.
  return kind != FieldKind::index && kind != FieldKind::random && kind != FieldKind::selection_set &&
      kind != FieldKind::data_source;
}
// Index Fields give FX one value for the whole raster: per pass of a repeating FX Group
// when they count Repeat Iteration (fx_repeat.hpp), otherwise their first member's.
inline bool effect_field_source(FieldKind kind) noexcept {
  return spatial_effect_field(kind) || kind == FieldKind::index;
}
// FX whose parameters vary per generated piece or line: their Index Fields count members.
inline bool effect_has_members(EffectType type) noexcept {
  return type == EffectType::slice || type == EffectType::coordinate_space || type == EffectType::speed_lines ||
      type == EffectType::rain_drops;
}
inline bool effect_accepts_field(EffectType type, FieldKind kind, std::string_view property = {}) noexcept {
  return property != "opacity" && effect_has_members(type)
      ? kind != FieldKind::selection_set : effect_field_source(kind);
}
// What Field creation offers: Index only where it counts something, the pieces of a
// member FX or the passes of an enclosing repeating FX Group or FX Graph Repeat zone. Opacity covers the whole
// raster, so even a member FX's Opacity Index Field only counts Repeat passes.
inline bool effect_owner_accepts_field(const Document& doc, const Uuid& owner, FieldKind kind, std::string_view property = {}) {
  for (const auto& definition : doc.appearance.style_definitions())
    for (const auto& effect : definition.effects)
      if (effect.id == owner) return effect_accepts_field(effect.type, kind, property) &&
          (kind != FieldKind::index || (effect_has_members(effect.type) && property != "opacity") ||
           fx_inside_repeat(definition.effects, effect) || fx_graph_member_in_zone(definition.effects, effect));
  return true;
}
inline std::optional<EffectSelection> field_effect(const Document& doc, const Uuid& id) {
  for (const auto& definition : doc.appearance.style_definitions())
    for (const auto& effect : definition.effects)
      if (effect.id == id) return EffectSelection{definition.id, id};
  // An object graph's FX node (graph_effects.hpp): its list belongs to the object.
  if (const auto object = graph_effect_object(doc, id)) return EffectSelection{*object, id};
  return {};
}
struct EffectFieldTarget final {
  std::string_view property, label;
  double base{}, minimum{}, maximum{}, neutral{};
  // Mask mode interpolates toward neutral on a log scale (positive ranges only).
  bool logarithmic_mask{};
};
// Mask mode's fade from neutral to the Field value at one sample. A logarithmic
// target clamps the Value result into its positive range first and the
// interpolated logarithm afterwards, so zero, negative or unbounded inputs stay finite.
inline double masked_effect_field_value(const EffectFieldTarget& target, double value, double weight) noexcept {
  if (!target.logarithmic_mask) return target.neutral + (value - target.neutral) * weight;
  const double low = std::log(target.minimum), high = std::log(target.maximum), neutral = std::log(target.neutral);
  const double sample = std::log(std::clamp(value, target.minimum, target.maximum));
  return std::exp(std::clamp(neutral + (sample - neutral) * weight, low, high));
}
// All drives every parameter target. Opacity and Speed Lines' Presence, Density
// and Clear Zone change which pixels or lines exist, so they need explicit layers.
inline bool effect_field_target_in_all(std::string_view property) noexcept {
  return property != "opacity" && property != kSpeedLinesPresence && property != kSpeedLinesDensity &&
      property != kSpeedLinesClearZone && property != kHalftoneFxReveal;
}
// This is the spatial renderer's capability table, not the animation registry.
// Opacity is deliberately independent: All on a blur changes its kernel only.
template<class Effect> std::vector<EffectFieldTarget> effect_field_targets(const Effect& e) {
  std::vector<EffectFieldTarget> result;
  const auto add = [&](std::string_view id, std::string_view label, double value,
                       double low, double high, double neutral = 0) {
    result.push_back({id, label, value, low, high, neutral});
  };
  switch (e.type) {
    case EffectType::color_simplify:
      for (const auto& field : kColorSimplifyParameters)
        if (field.spatial) add(field.property, field.label, e.color_simplify.*field.member,
            field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::kuwahara:
      for (const auto& field : kKuwaharaParameters)
        if (kuwahara_parameter_applies(e.kuwahara.mode, field.property))
          add(field.property, field.label, e.kuwahara.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::reaction_diffusion:
      for (const auto& field : kReactionDiffusionParameters)
        add(field.property, field.label, e.reaction_diffusion.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::lenia:
      for (const auto& field : kLeniaParameters)
        add(field.property, field.label, e.lenia.*field.member, field.minimum, field.maximum, field.neutral);
      for (const auto& field : kLeniaIntegerParameters)
        add(field.property, field.label, double(e.lenia.*field.member), field.minimum, field.maximum, field.minimum);
      break;
    case EffectType::flow_blur:
      for (const auto& field : kFlowBlurParameters)
        add(field.property, field.label, e.flow_blur.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::compression_cleanup:
      for (const auto& field : kCompressionCleanupParameters)
        if (field.spatial)
          add(field.property, field.label, e.compression_cleanup.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::ink_lines:
      for (const auto& field : kInkLinesParameters)
        add(field.property, field.label, e.ink_lines.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::deflicker:
      for (const auto& field : kDeflickerParameters)
        add(field.property, field.label, e.deflicker.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::display:
      for (const auto& field : kDisplayParameters)
        if (field.spatial) add(field.property, field.label, e.display.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::halftone:
      for (const auto& field : kHalftoneFxParameters)
        if (field.field_target && halftone_fx_parameter_applies(e.halftone, field.property))
          add(field.property, field.label, e.halftone.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::crosshatch:
      for (const auto& field : kCrosshatchParameters)
        add(field.property, field.label, e.crosshatch.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::video_denoise:
      for (const auto& field : kVideoDenoiseParameters)
        add(field.property, field.label, e.video_denoise.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::sharpen:
      for (const auto& field : kSharpenParameters)
        if (sharpen_parameter_applies(e.sharpen, field.property))
          add(field.property, field.label, e.sharpen.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::round_corners:
      for (const auto& field : kRoundCornersParameters)
        add(field.property, field.label, e.round_corners.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::distance:
      for (const auto& field : kDistanceParameters)
        add(field.property, field.label, e.distance.*field.member, field.minimum, field.maximum, field.neutral);
      // Bands rounds the Field value per pixel; Mask mode fades toward a smooth ramp.
      add(kDistanceBandsProperty, "Bands", double(e.distance.bands), 0, kDistanceMaxBands, 0);
      break;
    case EffectType::curvature:
      for (const auto& field : kCurvatureFxParameters)
        if (curvature_fx_property_applies(e.curvature, field.property))
          add(field.property, field.label, e.curvature.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::ambient_occlusion:
      for (const auto& field : kAmbientOcclusionParameters)
        add(field.property, field.label, e.ambient_occlusion.*field.member, field.minimum, field.maximum,
            field.neutral);
      // Directions rounds the Field value per pixel; Mask mode fades toward the fewest.
      add(kAmbientOcclusionDirectionsProperty, "Directions", double(e.ambient_occlusion.directions),
          kAmbientOcclusionMinDirections, kAmbientOcclusionMaxDirections, kAmbientOcclusionMinDirections);
      break;
    case EffectType::flood_fill:
      // Color Tolerance and Minimum Area decide whole islands and take no Field.
      for (const auto& field : kFloodFillParameters)
        if (flood_fill_field_target(field.property) && flood_fill_parameter_applies(e.flood_fill, field.property))
          add(field.property, field.label, e.flood_fill.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::stroke:
      for (const auto& field : kStrokeFxParameters)
        if (stroke_fx_parameter_applies(e.stroke, field.property))
          add(field.property, field.label, e.stroke.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::refine_matte:
      for (const auto& field : kRefineMatteParameters)
        add(field.property, field.label, e.refine_matte.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::seamless_blend:
      for (const auto& field : kSeamlessBlendParameters)
        if (seamless_blend_parameter_applies(e.seamless_blend, field.property))
          add(field.property, field.label, e.seamless_blend.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::vignette:
      for (const auto& field : kVignetteParameters) if (field.field)
        add(field.property, field.label, e.vignette.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::sdf_blend:
      for (const auto& field : kSdfBlendParameters)
        add(field.property, field.label, e.sdf_blend.*field.member, field.minimum, field.maximum, field.neutral);
      break;
    case EffectType::color_overlay:
      add("adjustment_mix", "Mix", e.adjustment_mix, 0, 1);
      break;
    case EffectType::color_replace:
      add("color_replace.tolerance", "Tolerance", e.color_replace.tolerance, 0, 1);
      add("color_replace.softness", "Softness", e.color_replace.softness, 0, 1);
      break;
    case EffectType::delta_keyer:
      for (const auto& field:delta_keyer_numbers())
        if (std::string_view(field.name)=="delta_keyer.gain" || std::string_view(field.name)=="delta_keyer.balance" ||
            std::string_view(field.name)=="delta_keyer.black_clip" || std::string_view(field.name)=="delta_keyer.white_clip" ||
            std::string_view(field.name)=="delta_keyer.matte_gamma" || std::string_view(field.name)=="delta_keyer.spill_strength" ||
            std::string_view(field.name)=="delta_keyer.spill_balance" || std::string_view(field.name)=="delta_keyer.spill_luma" ||
            std::string_view(field.name)=="delta_keyer.edge_mix")
          add(field.name,field.label,e.delta_keyer.*field.member,field.minimum,field.maximum);
      break;
    case EffectType::shadows_highlights:
      add("adjustment_mix", "Mix", e.adjustment_mix, 0, 1);
      for (const auto& field : shadows_highlights_fields)
        add(field.property, field.label, e.shadows_highlights.*field.member, field.minimum, field.maximum);
      break;
    case EffectType::temperature_tint:
      add("temperature_tint.temperature", "Temperature", e.temperature_tint.temperature, -1, 1);
      add("temperature_tint.tint", "Tint", e.temperature_tint.tint, -1, 1);
      break;
    case EffectType::auto_gain:
      add("auto_gain.analysis_mask", "Analysis Mask", 1, 0, 1);
      break;
    case EffectType::hsv_curves: {
      const auto amounts = hsv_curve_amounts(e.hsv);
      for (std::size_t i = 0; i < amounts.size(); ++i) add(kHsvCurveFieldTargets[i], kHsvCurveLabels[i], amounts[i], 0, 2);
      add(kHsvCurveFieldTargets.back(), "Hue Range Shift", e.hsv.hue_range_shift, -360, 360);
      break;
    }
    case EffectType::organic_flow:
      add("organic_flow.growth", "Growth", e.organic_flow.growth, 0, 2);
      add("organic_flow.flow", "Flow", e.organic_flow.flow, 0, 1000);
      add("organic_flow.source_influence", "Source Influence", e.organic_flow.source_influence, 0, 1);
      add("organic_flow.restore", "Restore", e.organic_flow.restore, 0, 1);
      break;
    case EffectType::ink_bleed:
      add("ink_bleed.spread", "Spread", e.ink_bleed.spread, 0, 1000);
      add("ink_bleed.reach", "Reach", e.ink_bleed.reach, 0, 1000);
      add("ink_bleed.dilution", "Dilution", e.ink_bleed.dilution, 0, 1);
      break;
    case EffectType::databend:
#define DATABEND_NUMBER(TYPE, MEMBER, DEFAULT, LOW, HIGH, STEP, SCALE, SPATIAL, LABEL, TIP) \
      if (SPATIAL) add("databend." #MEMBER, LABEL, e.databend.MEMBER, LOW, HIGH, LOW > 0 ? LOW : 0);
#include "databend_numbers.inc"
#undef DATABEND_NUMBER
      break;
    case EffectType::pixel_sort:
#define PIXEL_SORT_NUMBER(TYPE, MEMBER, DEFAULT, LOW, HIGH, STEP, SCALE, NEUTRAL, SPATIAL, LABEL, TIP) \
      if (SPATIAL) add("pixel_sort." #MEMBER, LABEL, e.pixel_sort.MEMBER, LOW, HIGH, NEUTRAL);
#include "pixel_sort_numbers.inc"
#undef PIXEL_SORT_NUMBER
      break;
    case EffectType::gradient_map:
      add("gradient_map.strength", "Strength", e.gradient_map.strength, 0, 1);
      add("gradient_map.position", "Position", e.gradient_map.position, 0, 1);
      break;
    case EffectType::slope_blur:
      for (const auto& p : kSlopeBlurParameters) {
        add(p.property, p.label, e.slope_blur.*p.member, p.minimum, p.maximum, p.neutral);
      }
      break;
    case EffectType::texture_blend:
      for (const auto& p : kTextureBlendParameters) {
        const bool height = p.property == "texture_blend.height_offset" || p.property == "texture_blend.softness";
        const bool normal = p.property == "texture_blend.base_strength" || p.property == "texture_blend.detail_strength";
        if ((height && e.texture_blend.mode != TextureBlendMode::height) ||
            (normal && e.texture_blend.mode != TextureBlendMode::normal)) continue;
        add(p.property, p.label, e.texture_blend.*p.member, p.minimum, p.maximum, p.neutral);
      }
      break;
    case EffectType::st_map:
      for (const auto& p : kStMapParameters)
        if (p.field) add(p.property, p.label, e.st_map.*p.member, p.minimum, p.maximum, p.neutral);
      break;
    case EffectType::focus_blur:
      for (const auto& p : kFocusBlurParameters)
        if (p.field) add(p.property, p.label, e.focus_blur.*p.member, p.minimum, p.maximum, p.neutral);
      add(kFocusBlurBladesProperty, "Blades", e.focus_blur.blades, 0, kFocusBlurMaximumBlades, 0);
      break;
    case EffectType::surface_map:
      add("surface_map.thickness","Thickness",e.surface_map.thickness,0,10000);
      add("surface_map.height_strength","Height Strength",e.surface_map.height_strength,0,100);
      add("surface_map.ior","IOR",e.surface_map.ior,1,3,1);
      add("surface_map.dispersion","Dispersion",e.surface_map.dispersion,0,1);
      add("surface_map.roughness","Roughness",e.surface_map.roughness,0,100);
      add("surface_map.reflection_amount","Reflection",e.surface_map.reflection_amount,0,1);
      add("surface_map.rotation","Source Rotation",e.surface_map.rotation,-36000,36000);
      add("surface_map.scale","Source Scale",e.surface_map.scale,.01,100,1);
      add("surface_map.offset_x","Source Offset X",e.surface_map.offset_x,-10000,10000);
      add("surface_map.offset_y","Source Offset Y",e.surface_map.offset_y,-10000,10000);
      add("surface_map.reflection_rotation","Reflection Rotation",e.surface_map.reflection_rotation,-36000,36000);
      add("surface_map.reflection_scale","Reflection Scale",e.surface_map.reflection_scale,.01,100,1);
      add("surface_map.reflection_offset_x","Reflection Offset X",e.surface_map.reflection_offset_x,-10000,10000);
      add("surface_map.reflection_offset_y","Reflection Offset Y",e.surface_map.reflection_offset_y,-10000,10000);break;
    case EffectType::fragment_shift:
      add("fragment_shift.breakup", "Breakup", e.fragment_shift.breakup, 0, 1);
      add("fragment_shift.scale", "Fragment Size", e.fragment_shift.scale, .001, 1, .001);
      add("fragment_shift.reveal", "Reveal", e.fragment_shift.reveal, 0, 1, 1);
      add("fragment_shift.displacement", "Displacement", e.fragment_shift.displacement, 0, 1);
      add("fragment_shift.detail_preservation", "Detail Preservation", e.fragment_shift.detail_preservation, 0, 1);
      add("fragment_shift.structure_preservation", "Structure Preservation", e.fragment_shift.structure_preservation, 0, 1);
      add("fragment_shift.randomness", "Randomness", e.fragment_shift.randomness, 0, 1);
      add("fragment_shift.evolution", "Evolution", e.fragment_shift.evolution, -100000, 100000);
      add("fragment_shift.direction", "Direction", e.fragment_shift.direction, -3600, 3600);
      add("fragment_shift.grouping", "Grouping", e.fragment_shift.grouping, 0, 1);
      break;
    case EffectType::contour_lines:
      if(e.contour.distribution==ContourDistribution::spacing)
        add("contour.spacing","Spacing",e.contour.spacing,0,1);
      add("contour.offset","Offset",e.contour.offset,-100,100);
      add("contour.thickness","Thickness",e.contour.thickness,0,1000);
      break;
    case EffectType::temporal_shift:
      add("temporal_shift.offset", e.temporal_shift.units == TemporalShiftUnits::frames ? "Time Offset (frames)" : "Time Offset (s)",
          e.temporal_shift.offset, -3600, 3600);
      break;
    case EffectType::datamosh:
      add("datamosh.motion_strength", "Motion Strength", e.datamosh.motion_strength, 0, 4);
      add("datamosh.persistence", "Persistence", e.datamosh.persistence, 0, 1);
      add("datamosh.refresh_amount", "Refresh Amount", e.datamosh.refresh_amount, 0, 1);
      add("datamosh.corruption", "Corruption", e.datamosh.corruption, 0, 1);
      add("datamosh.gravity_speed", "Gravity Speed", e.datamosh.gravity_speed, 0, 2000);
      add("datamosh.gravity_direction", "Gravity Direction", e.datamosh.gravity_direction, -3600, 3600);
      add("datamosh.channel_split", "RGB Split", e.datamosh.channel_split, 0, 1);
      add("datamosh.hue_shift", "Trail Hue Shift", e.datamosh.hue_shift, -3600, 3600);
      add("datamosh.saturation_decay", "Saturation Decay", e.datamosh.saturation_decay, 0, 1);
      add("datamosh.quantization", "Trail Quantization", e.datamosh.quantization, 0, 1);
      break;
    case EffectType::erode_dilate:
      add("morphology.distance", "Distance", e.morphology.distance, -10000, 10000);
      add("morphology.angle", "Angle", e.morphology.angle, -3600, 3600);
      add("morphology.aspect", "Aspect", e.morphology.aspect, -100, 100);
      add("morphology.brightness_response", "Brightness response", e.morphology.brightness_response, -100, 100, 100);
      add("morphology.highlight_threshold", "Highlight Threshold", e.morphology.highlight_threshold, 0, 1000);
      add("morphology.highlight_knee", "Highlight Knee", e.morphology.highlight_knee, 0, 100, 10);
      add("morphology.falloff", "Falloff", e.morphology.falloff, 0, 100);
      add("morphology.fringe", "Fringe", e.morphology.fringe, -50, 50);
      break;
    case EffectType::corner_pin:
      add("corner_pin.strength", "Strength", e.corner_pin.strength, 0, 1, 0);
      break;
    case EffectType::transform:
      add("transform.position_x", "Position X", e.transform.position_x, -1.e6, 1.e6);
      add("transform.position_y", "Position Y", e.transform.position_y, -1.e6, 1.e6);
      add("transform.rotation", "Rotation", e.transform.rotation, -3600, 3600);
      add("transform.scale_x", "Scale X", e.transform.scale_x, -100, 100, 1);
      if (!e.transform.uniform_scale) add("transform.scale_y", "Scale Y", e.transform.scale_y, -100, 100, 1);
      add("transform.pivot_x", "Pivot X", e.transform.pivot_x, -1.e6, 1.e6);
      add("transform.pivot_y", "Pivot Y", e.transform.pivot_y, -1.e6, 1.e6);
      break;
    case EffectType::lens_distortion:
      for (const auto& property : lens_distortion_properties())
        if (property.spatial) add(property.id, property.label, property.read(e.lens_distortion),
            property.minimum, property.maximum, property.neutral);
      break;
    case EffectType::swirl:
      add("swirl.strength", "Strength", e.swirl.strength, -1000000, 1000000, 0);
      break;
    case EffectType::noise: {
      // Field-driven Offset, Scale X/Y and Rotation move, stretch and turn the noise per pixel:
      // a Noise Field on Offset warps it.
      const auto& noise = e.noise_texture.noise;
      add("noise.offset_x", "Offset X", noise.offset_x, -1000000, 1000000);
      add("noise.offset_y", "Offset Y", noise.offset_y, -1000000, 1000000);
      add("noise.scale_x", "Scale X", noise.scale_x, 1, 10000, 100);
      add("noise.scale_y", "Scale Y", noise.scale_y, 1, 10000, 100);
      add("noise.rotation", "Rotation", noise.rotation, -1000000, 1000000);
      break;
    }
    case EffectType::noise_deform:
      add("noise_deform_amount_x", "Amount X", e.noise_deform_amount.x, -10000, 10000);
      add("noise_deform_amount_y", "Amount Y", e.noise_deform_amount.y, -10000, 10000);
      break;
    case EffectType::tone:
      for (const auto& property : tone_properties())
        if (property.field_target && tone_property_applies(e.tone, property.id))
          add(property.id, property.label, e.tone.*property.member, property.minimum, property.maximum, property.neutral);
      break;
    case EffectType::rain_drops:
      // Sampled per drop at its position, never as pixel maps.
      for (const auto& property : rain_drops_properties())
        if (property.field_target)
          add(property.id, property.label, e.rain_drops.*property.member, property.minimum, property.maximum, property.neutral);
      break;
    case EffectType::speed_lines:
      // Sampled once per line (and along it for Clear Zone), never as pixel maps.
      for (const auto& property : speed_lines_properties())
        if (property.field_target && speed_lines_property_applies(e.speed_lines, property.id))
          add(property.id, property.label, e.speed_lines.*property.member, property.minimum, property.maximum, property.neutral);
      // Mask mode on these keeps lines where the Field is (Presence, Density)
      // or clears them there (Clear Zone).
      add(kSpeedLinesPresence, "Presence", 1, 0, 1, 0);
      add(kSpeedLinesDensity, "Density", 1, 0, 100, 0);
      add(kSpeedLinesClearZone, "Clear Zone", 1, 0, 1, 0);
      break;
    case EffectType::lens_flare:
      // Fields only occlude the light (coverage over its disc); no parameter and not
      // the FX Opacity is a Field target.
      add(kLensFlareOcclusionTarget, kLensFlareOcclusionLabel, 0, 0, 1, 0);
      return result;
    case EffectType::light_wrap:
      for (const auto& property : light_wrap_properties())
        if (property.field_target && light_wrap_property_applies(e.light_wrap, property.id))
          add(property.id, property.label, e.light_wrap.*property.member, property.minimum, property.maximum, property.neutral);
      break;
    case EffectType::bevel_emboss:
      add("bevel.width", "Width", e.bevel.width, 0, 10000);
      add("bevel.depth", "Depth", e.bevel.depth, 0, 10000);
      if (bevel_spans_outline(e.bevel.mode) && e.bevel.separate_outer) {
        add("bevel.outer_width", "Outer Width", e.bevel.outer_width, 0, 10000);
        add("bevel.outer_depth", "Outer Depth", e.bevel.outer_depth, 0, 10000);
      }
      if (e.bevel.texture_enabled) add("bevel.texture_amount", "Texture Depth", e.bevel.texture_amount, -1, 1);
      break;
    case EffectType::coordinate_space:
      for (const auto& property : coordinate_properties())
        if (property.spatial && coordinate_property_visible(property, e.coordinate_space))
          add(property.id, property.label, property.read(e.coordinate_space), property.minimum, property.maximum, property.neutral);
      break;
    case EffectType::recursive_repeat:
      for (const auto& property : recursive_properties())
        if (recursive_field_sampling(property, e.recursive_repeat) != RecursiveFieldSampling::none)
          add(property.id, property.label, property.read(e.recursive_repeat), property.minimum, property.maximum, property.neutral);
      break;
    case EffectType::kaleidoscope:
      add("kaleidoscope.pattern_size", "Pattern Size", e.kaleidoscope.pattern_size, .001, 1.e6, 96);
      add("kaleidoscope.angle", "Axis Angle", e.kaleidoscope.angle, -3600, 3600);
      add("kaleidoscope.center_x", "Center X", e.kaleidoscope.center_x, -1.e6, 1.e6);
      add("kaleidoscope.center_y", "Center Y", e.kaleidoscope.center_y, -1.e6, 1.e6);
      add("kaleidoscope.source_x", "Source Offset X", e.kaleidoscope.source_x, -1.e6, 1.e6);
      add("kaleidoscope.source_y", "Source Offset Y", e.kaleidoscope.source_y, -1.e6, 1.e6);
      add("kaleidoscope.source_rotation", "Source Rotation", e.kaleidoscope.source_rotation, -3600, 3600);
      add("kaleidoscope.source_scale", "Source Zoom", e.kaleidoscope.source_scale, .001, 100, 1);
      break;
    case EffectType::slice:
      if (e.slice.mode==SliceMode::grid) {
        add("slice.column_size","Column Width",1,.001,100,1);
        add("slice.row_size","Row Height",1,.001,100,1);
      }
      for (const auto& channel:slice_field_channels)
        if (!e.slice.uniform_scale || channel.member!=&SliceSettings::scale_y)
          add(channel.property,channel.label,e.slice.*channel.member,channel.minimum,channel.maximum,channel.neutral);
      break;
    case EffectType::lens_blur:
    case EffectType::high_pass:
    case EffectType::gaussian_blur: add("blur_radius", "Radius", e.blur_radius, 0, 10000); break;
    case EffectType::streaks:
      add("blur_radius","Length",e.blur_radius,0,10000);
      add("light_intensity","Intensity",e.light_intensity,0,100); break;
    case EffectType::bloom:
    case EffectType::halation:
      add("blur_radius","Radius",e.blur_radius,0,10000);
      add("light_intensity","Intensity",e.light_intensity,0,100); break;
    case EffectType::light_rays:
      add("projected_length","Reach",e.projected_length,0,10000);
      add("blur_radius","Softness",e.blur_radius,0,10000);
      add("light_intensity","Intensity",e.light_intensity,0,100); break;
    case EffectType::exponential_glow:
      add("blur_radius", "Radius", e.blur_radius, 0, 10000);
      add("spread_radius", "Spread", e.spread_radius, 0, 10000);
      add("light_intensity", "Intensity", e.light_intensity, 0, 100); break;
    case EffectType::drop_shadow:
    case EffectType::inner_shadow:
      add("shadow_x", "Offset X", e.shadow_offset.x, -100000, 100000);
      add("shadow_y", "Offset Y", e.shadow_offset.y, -100000, 100000);
      [[fallthrough]];
    case EffectType::outer_glow:
    case EffectType::inner_glow:
      add("blur_radius", "Radius", e.blur_radius, 0, 10000);
      add("spread_radius", "Spread", e.spread_radius, 0, 10000); break;
    case EffectType::directional_blur:
      add("directional_distance", "Distance", e.directional_distance, 0, 10000);
      add("directional_angle", "Angle", e.directional_angle, -180, 180); break;
    case EffectType::radial_blur:
      add("radial_blur_distance", "Distance", e.radial_blur_distance, 0, 10000);
      add("radial_blur_center_x", "Center X", e.radial_blur_center_x, -1.0e6, 1.0e6);
      add("radial_blur_center_y", "Center Y", e.radial_blur_center_y, -1.0e6, 1.0e6);
      break;
    case EffectType::path_blur:
      add("path_blur_distance", "Distance", e.path_blur_distance, 0, 10000);
      add("path_blur_radius", "Radius", e.path_blur_radius, 0, 10000); break;
    case EffectType::mosaic:
      for (const auto& spec : kMosaicParameters)
        if (mosaic_parameter_applies(e.mosaic, spec.property))
          add(spec.property, spec.label, e.mosaic.*spec.member, spec.minimum, spec.maximum, MosaicSettings{}.*spec.member);
      break;
    case EffectType::pixelate: add("pixelate_size", "Pixel Size", e.pixelate_size, 1, 1000, 1); break;
    case EffectType::threshold:
      add("threshold.threshold", "Threshold", e.threshold.threshold, 0, 1, .5);
      if (e.threshold.mode == ThresholdMode::inside || e.threshold.mode == ThresholdMode::outside)
        add("threshold.upper", "Upper Threshold", e.threshold.upper, 0, 1, .75);
      add("threshold.softness", "Softness", e.threshold.softness, 0, 1);
      if (e.threshold.input == ThresholdInput::rgb || e.threshold.input == ThresholdInput::luminance_rgb)
        add("threshold.rgb_split", "RGB Split", e.threshold.rgb_split, -1, 1);
      break;
    case EffectType::posterize: {
      // Only the active Channels mode's level counts are spatial targets; the
      // others keep their values and assignments while dormant.
      const auto levels = [&](std::string_view id, std::string_view label, double value) {
        result.push_back({id, label, value, kPosterizeMinLevels, kPosterizeMaxLevels, kPosterizeMaxLevels, true});
      };
      if (e.posterize.channels == PosterizeChannels::together) levels("posterize.levels", "Levels", e.posterize.levels);
      else {
        levels("posterize.red_levels", "Red Levels", e.posterize.red_levels);
        levels("posterize.green_levels", "Green Levels", e.posterize.green_levels);
        levels("posterize.blue_levels", "Blue Levels", e.posterize.blue_levels);
      }
      break;
    }
    case EffectType::invert_colors:
      if (e.invert_colors.channels == InvertColorsChannels::together)
        add("invert_colors.amount", "RGB", e.invert_colors.amount, 0, 1);
      else {
        add("invert_colors.red", "Red", e.invert_colors.red, 0, 1);
        add("invert_colors.green", "Green", e.invert_colors.green, 0, 1);
        add("invert_colors.blue", "Blue", e.invert_colors.blue, 0, 1);
        add("invert_colors.alpha", "Alpha", e.invert_colors.alpha, 0, 1);
      }
      break;
    case EffectType::chromatic_aberration:
      add("chromatic_aberration_distance", "Distance", e.chromatic_aberration_distance, 0, 10000);
      add("chromatic_aberration_angle", "Angle", e.chromatic_aberration_angle, -180, 180); break;
    case EffectType::hue_saturation_luminance:
      add("hue_shift", "Hue Shift", e.hue_shift, -180, 180);
      add("saturation", "Saturation", e.saturation, -1, 1);
      add("luminance", "Luminance", e.luminance, -1, 1);
      add("colorize_hue", "Colorize Hue", e.colorize_hue, 0, 360);
      add("colorize_saturation", "Colorize Saturation", e.colorize_saturation, 0, 1); break;
    case EffectType::channel_shuffle:
      add("channel_shuffle.red_amount", "Red Amount", e.channel_shuffle.red_amount, 0, 1);
      add("channel_shuffle.green_amount", "Green Amount", e.channel_shuffle.green_amount, 0, 1);
      add("channel_shuffle.blue_amount", "Blue Amount", e.channel_shuffle.blue_amount, 0, 1);
      add("channel_shuffle.alpha_amount", "Alpha Amount", e.channel_shuffle.alpha_amount, 0, 1); break;
    case EffectType::brightness_contrast_gamma:
      add("brightness", "Brightness", e.brightness, -1, 1);
      add("contrast", "Contrast", e.contrast, -1, 1);
      add("gamma", "Gamma", e.gamma, .01, 10, 1); break;
    default: break;
  }
  if (e.type != EffectType::unknown) add("opacity", "Opacity", e.opacity, 0, 1);
  return result;
}
// Resolve All to effect parameters; common Opacity is an explicit-only target.
std::vector<FieldAssignment> effect_field_layers(const EffectEntry& effect);
bool valid_effect_field_sources(const Document& document, EffectType type, const std::vector<FieldAssignment>& layers);
} // namespace vecto::core
