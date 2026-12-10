#pragma once
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/profile_animation.hpp"
#include "vecto/core/spectral_refraction_animation.hpp"
#include "vecto/core/lens_flare_animation.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <array>
#include <cmath>
#include <type_traits>
#include <utility>

namespace vecto::core {
inline constexpr std::array<std::string_view,5> kEffectChannelNames{"master","red","green","blue","alpha"};
inline std::string effect_levels_field(std::size_t channel, std::string_view field) {
  return channel < kEffectChannelNames.size()
      ? "levels." + std::string(kEffectChannelNames[channel]) + "." + std::string(field) : std::string{};
}

inline std::string effect_curve_point_field(std::size_t channel,const Uuid& point,std::string_view field) {
  return channel<kEffectChannelNames.size() ? "curves."+std::string(kEffectChannelNames[channel])+".point."+point.text()+"."+std::string(field) : std::string{};
}

inline constexpr std::array<std::string_view,3> kEchoProfileNames{"opacity","hue","scale"};
inline std::string effect_echo_point_field(std::size_t channel,const Uuid& point,std::string_view field) {
  return channel<kEchoProfileNames.size() ? "echo."+std::string(kEchoProfileNames[channel])+".point."+point.text()+"."+std::string(field) : std::string{};
}

template<class Effect, class Visitor>
bool visit_effect_animation_field(Effect& e, std::string_view field, Visitor&& visit) {
  if (e.type == EffectType::unknown) return false;
  if (e.type == EffectType::spectral_refraction && field.starts_with("spectral_refraction."))
    return visit_spectral_refraction_field(e.spectral_refraction, field, std::forward<Visitor>(visit));
  if (e.type == EffectType::lens_flare && is_lens_flare_component_field(field))
    return visit_lens_flare_element_field(e.lens_flare, field, std::forward<Visitor>(visit));
  if (e.type == EffectType::swirl) {
    auto& points = e.swirl.remap;
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto prefix = swirl_remap_field(points[i].id, {});
      if (!field.starts_with(prefix)) continue;
      const auto coordinate = field.substr(prefix.size());
      return profile_animation_field_used(coordinate, i, points.size()) &&
          visit_profile_animation_field(points[i], coordinate, std::forward<Visitor>(visit), 0., 1.);
    }
  }
  if (e.type == EffectType::erode_dilate) {
    auto& points = e.morphology.profile;
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto prefix = morphology_profile_field(points[i].id, {});
      if (!field.starts_with(prefix)) continue;
      const auto coordinate = field.substr(prefix.size());
      return profile_animation_field_used(coordinate, i, points.size()) &&
          visit_profile_animation_field(points[i], coordinate, std::forward<Visitor>(visit), 0., 1.);
    }
  }
  if (e.type == EffectType::light_wrap) {
    auto& points = e.light_wrap.falloff;
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto prefix = light_wrap_falloff_field(points[i].id, {});
      if (!field.starts_with(prefix)) continue;
      const auto coordinate = field.substr(prefix.size());
      return profile_animation_field_used(coordinate, i, points.size()) &&
          visit_profile_animation_field(points[i], coordinate, std::forward<Visitor>(visit), 0., 1.);
    }
  }
  if (e.type == EffectType::distance) {
    auto& points = e.distance.falloff;
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto prefix = distance_falloff_field(points[i].id, {});
      if (!field.starts_with(prefix)) continue;
      const auto coordinate = field.substr(prefix.size());
      return profile_animation_field_used(coordinate, i, points.size()) &&
          visit_profile_animation_field(points[i], coordinate, std::forward<Visitor>(visit), 0., 1.);
    }
  }
  if (e.type == EffectType::auto_gain) {
    auto& points = e.auto_gain.remap;
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto prefix = auto_gain_remap_field(points[i].id, {});
      if (!field.starts_with(prefix)) continue;
      const auto coordinate = field.substr(prefix.size());
      return profile_animation_field_used(coordinate, i, points.size()) &&
          visit_profile_animation_field(points[i], coordinate, std::forward<Visitor>(visit), 0., 1.);
    }
  }
  if (e.type == EffectType::hsv_curves) {
    for (std::size_t channel = 0; channel < e.hsv.curves.size(); ++channel) {
      auto& points = e.hsv.curves[channel];
      for (std::size_t i = 0; i < points.size(); ++i) {
        const auto prefix = hsv_curve_point_field(channel, points[i].id, {});
        if (!field.starts_with(prefix)) continue;
        const auto coordinate = field.substr(prefix.size());
        return hsv_curve_field_used(channel, coordinate, i, points.size()) &&
            visit_profile_animation_field(points[i], coordinate, std::forward<Visitor>(visit), -1., 1.);
      }
    }
  }
  if (e.type == EffectType::organic_flow) {
    if (field.starts_with("noise."))
      return visit_noise_animation_field(e.organic_flow.noise,field.substr(6),std::forward<Visitor>(visit),true);
    for (std::size_t i=0;i<e.organic_flow.source_remap.size();++i) {
      auto& point=e.organic_flow.source_remap[i]; const auto prefix=organic_source_remap_field(point.id,{});
      if (!field.starts_with(prefix)) continue;
      const auto coordinate=field.substr(prefix.size());
      return profile_animation_field_used(coordinate,i,e.organic_flow.source_remap.size()) &&
          visit_profile_animation_field(point,coordinate,std::forward<Visitor>(visit),0.,1.);
    }
  }
  if(e.type==EffectType::surface_map) {
    for(std::size_t i=0;i<e.surface_map.response.size();++i) {
      auto& point=e.surface_map.response[i]; const auto prefix=surface_response_field(point.id,{});
      if(!field.starts_with(prefix)) continue;
      const auto coordinate=field.substr(prefix.size());
      return profile_animation_field_used(coordinate,i,e.surface_map.response.size()) &&
          visit_profile_animation_field(point,coordinate,std::forward<Visitor>(visit),0.,1.);
    }
  }
  if(e.type==EffectType::contour_lines) {
    for(auto& stop:e.contour.stops) {
      if(field==noise_texture_stop_field(stop.id,"offset")) return visit(stop.offset,0.,1.);
      if(field==noise_texture_stop_field(stop.id,"color")) return visit(stop.color,0.,1.);
    }
    for(std::size_t i=0;i<e.contour.remap.size();++i) {
      auto& point=e.contour.remap[i];const auto prefix=contour_remap_field(point.id,{});
      if(!field.starts_with(prefix)) continue;
      const auto coordinate=field.substr(prefix.size());
      return profile_animation_field_used(coordinate,i,e.contour.remap.size()) &&
          visit_profile_animation_field(point,coordinate,std::forward<Visitor>(visit),0.,1.);
    }
  }
  if (uses_effect_color_ramp(e.type)) {
    if (e.type == EffectType::noise && field.starts_with("noise."))
      return visit_noise_animation_field(e.noise_texture.noise, field.substr(6), std::forward<Visitor>(visit), true);
    for (auto& stop : e.noise_texture.stops) {
      if (field == noise_texture_stop_field(stop.id, "offset")) return visit(stop.offset, 0., 1.);
      if (field == noise_texture_stop_field(stop.id, "color")) return visit(stop.color, 0., 1.);
    }
  }
  if(e.type==EffectType::transition && field.starts_with("noise."))
    return visit_noise_animation_field(e.transition_noise,field.substr(6),std::forward<Visitor>(visit),true);
  if(e.type==EffectType::noise_deform && field.starts_with("noise."))
    return visit_noise_animation_field(e.noise_deform_noise,field.substr(6),std::forward<Visitor>(visit),true);
  if(e.type==EffectType::curves && field.starts_with("curves.")) {
    const auto tail=field.substr(7);
    for(std::size_t channel=0;channel<kEffectChannelNames.size();++channel) {
      const auto name=kEffectChannelNames[channel];
      if(!tail.starts_with(name) || !tail.substr(name.size()).starts_with(".point.")) continue;
      const auto target=tail.substr(name.size()+7);
      for(auto& point:e.curves.channels[channel])
        if(target.starts_with(point.id.text()) && target.size()>point.id.text().size() && target[point.id.text().size()]=='.')
          return visit_profile_animation_field(point,target.substr(point.id.text().size()+1),std::forward<Visitor>(visit));
    }
    return false;
  }
  if(e.type==EffectType::echo && field.starts_with("echo.")) {
    const auto tail=field.substr(5);
    for(std::size_t channel=0;channel<kEchoProfileNames.size();++channel) {
      const auto name=kEchoProfileNames[channel];
      if(!tail.starts_with(name) || !tail.substr(name.size()).starts_with(".point.")) continue;
      const auto target=tail.substr(name.size()+7);
      auto& points=e.echo_profiles[channel];
      for(std::size_t index=0;index<points.size();++index) {
        auto& point=points[index];
        if(!target.starts_with(point.id.text()) || target.size()<=point.id.text().size() || target[point.id.text().size()]!='.') continue;
        const auto coordinate=target.substr(point.id.text().size()+1);
        return profile_animation_field_used(coordinate,index,points.size()) &&
            visit_profile_animation_field(point,coordinate,std::forward<Visitor>(visit),
                channel==1 ? -180.0 : 0.0,channel==1 ? 180.0 : channel==2 ? 2.0 : 1.0);
      }
    }
    return false;
  }
  if (e.type==EffectType::bevel_emboss && field.starts_with("bevel.profile.")) {
    for (std::size_t channel=0;channel<e.bevel_profiles.size();++channel) {
      auto& points=e.bevel_profiles[channel];
      for (std::size_t index=0;index<points.size();++index) {
        auto& point=points[index];
        const auto prefix=effect_bevel_point_field(channel,point.id,{});
        if (!field.starts_with(prefix)) continue;
        const auto coordinate=field.substr(prefix.size());
        return profile_animation_field_used(coordinate,index,points.size()) &&
            visit_profile_animation_field(point,coordinate,std::forward<Visitor>(visit),0.,1.);
      }
    }
    return false;
  }
  const bool light=effect_category(e.type)==EffectCategory::light_and_shadow && !light_effect_without_shadow(e.type);
  const bool adjustment=effect_category(e.type)==EffectCategory::color;
  const bool grain=e.type==EffectType::film_grain;
  const bool hsl=e.type==EffectType::hue_saturation_luminance;
  const bool bcg=e.type==EffectType::brightness_contrast_gamma;
#define FIELD(ID, MEMBER, EDIT, ELIGIBLE, LOW, HIGH) \
  if (field==ID && (ELIGIBLE)) return visit(e.MEMBER,double(LOW),double(HIGH));
#include "effect_animation_fields.inc"
#undef FIELD
  if (e.type == EffectType::neighborhood_filter && field.starts_with("neighborhood."))
    return visit_neighborhood_cell(e.neighborhood, field, visit);
  if (e.type==EffectType::levels) for (std::size_t i=0;i<kEffectChannelNames.size();++i) {
    auto tail=field;
    if (!tail.starts_with("levels.")) break;
    tail.remove_prefix(7);
    if (!tail.starts_with(kEffectChannelNames[i])) continue;
    tail.remove_prefix(kEffectChannelNames[i].size());
    if (tail==".input_black") return visit(e.levels.channels[i].input_black,0.,1.);
    if (tail==".input_white") return visit(e.levels.channels[i].input_white,0.,1.);
    if (tail==".gamma") return visit(e.levels.channels[i].gamma,.01,10.);
    if (tail==".output_black") return visit(e.levels.channels[i].output_black,0.,1.);
    if (tail==".output_white") return visit(e.levels.channels[i].output_white,0.,1.);
  }
  return false;
}

template <class D> [[nodiscard]] match_const_t<D, EffectEntry>* effect_animation_target_in(D& doc, const Uuid& owner,
                                                  std::string_view& property) {
  if (!property.starts_with("effect.")) return nullptr;
  auto tail=property.substr(7);
  // A Style definition's FX, or an FX node of an object's graph (graph_effects.hpp).
  auto* effects=[&]() -> match_const_t<D, std::vector<EffectEntry>>* {
    if (auto* definition=find_in<StyleDefinitionIntent>(doc, owner)) return &definition->effects;
    constexpr std::size_t kId=36;
    if (tail.size()<=kId || tail[kId]!='.') return nullptr;
    const std::string member(tail.substr(0, kId));
    if (!is_uuid_v7(member)) return nullptr;
    return effect_list_in(doc, owner, Uuid{member});
  }();
  if (!effects) return nullptr;
  for (auto& effect : *effects)
    if (tail.starts_with(effect.id.text()) && tail.size()>effect.id.text().size() && tail[effect.id.text().size()]=='.') {
      property=tail.substr(effect.id.text().size()+1); return &effect;
    }
  return nullptr;
}
[[nodiscard]] inline const EffectEntry* effect_animation_target(const Document& doc, const Uuid& owner,
                                                  std::string_view& property) { return effect_animation_target_in(doc, owner, property); }
[[nodiscard]] inline EffectEntry* mutable_effect_animation_target(Document& doc, const Uuid& owner,
                                                  std::string_view& property) { return effect_animation_target_in(doc, owner, property); }

template<class T> std::string_view effect_animation_enum_name(T value) {
  if constexpr (std::is_same_v<T,GradientStopInterpolation>) return gradient_stop_interpolation_name(value);
  else if constexpr (std::is_same_v<T,SpectralInteraction>) return spectral_interaction_name(value);
  else if constexpr (keyer_enum_names<T>.size()>0) return keyer_enum_name(value);
  else if constexpr (std::is_same_v<T,AutoGainMode>) return auto_gain_mode_name(value);
  else if constexpr (std::is_same_v<T,ImageFieldChannel>) return image_field_channel_name(value);
  else
  if constexpr (databend_enum_names<T>.size() > 0) return databend_enum_name(value);
  else
  if constexpr (normal_map_enum_names<T>.size() > 0) return normal_map_enum_name(value);
  else if constexpr (std::is_same_v<T,LightColorMode>) return light_color_mode_name(value);
  else if constexpr (std::is_same_v<T,ShadowSpace>) return shadow_space_name(value);
  else if constexpr (contour_enum_names<T>.size() > 0) return contour_enum_name(value);
  else if constexpr (surface_map_enum_names<T>.size() > 0) return surface_map_enum_name(value);
  else
  if constexpr (std::is_same_v<T, TemporalBoundary>) return temporal_boundary_name(value);
  else
  if constexpr (std::is_same_v<T, TemporalShiftUnits>) return temporal_shift_units_name(value);
  else
  if constexpr (std::is_same_v<T, MorphologyEdgeQuality>) return morphology_edge_quality_name(value);
  else
  if constexpr (std::is_same_v<T, MorphologyNeighborhood>) return morphology_neighborhood_name(value);
  else
  if constexpr (mask_enum_names<T>.size() > 0) return mask_enum_name(value);
  else if constexpr (merge_enum_names<T>.size() > 0) return merge_enum_name(value);
  else if constexpr (object_image_enum_names<T>.size() > 0) return object_image_enum_name(value);
  else if constexpr (combine_channels_enum_names<T>.size() > 0) return combine_channels_enum_name(value);
  else
  if constexpr (std::is_same_v<T, FragmentShiftMode>) return fragment_shift_mode_name(value);
  else
  if constexpr (pixel_sort_enum_names<T>.size() > 0) return pixel_sort_enum_name(value);
  else
  if constexpr (channel_shuffle_enum_names<T>.size() > 0) return channel_shuffle_enum_name(value);
  else
  if constexpr (threshold_names<T>.size() > 0) return threshold_name(value);
  else
  if constexpr (std::is_same_v<T, PosterizeChannels>) return posterize_channels_name(value);
  else
  if constexpr (std::is_same_v<T, InvertColorsChannels>) return invert_colors_channels_name(value);
  else
  if constexpr (std::is_same_v<T, KuwaharaMode>) return kuwahara_mode_name(value);
  else
  if constexpr (std::is_same_v<T, DisplayLayout> || std::is_same_v<T, DisplaySpace> || std::is_same_v<T, DisplaySampling>) return display_name(value);
  else
  if constexpr (std::is_same_v<T, CrosshatchInk> || std::is_same_v<T, CrosshatchTone> || std::is_same_v<T, CrosshatchDirection> || std::is_same_v<T, CrosshatchAnchoring> || std::is_same_v<T, CrosshatchMode> || std::is_same_v<T, CrosshatchBrushTexture>) return crosshatch_name(value);
  else
  if constexpr (std::is_same_v<T, ReactionDiffusionSeed>) return reaction_diffusion_seed_name(value);
  else
  if constexpr (std::is_same_v<T, ReactionDiffusionMode>) return reaction_diffusion_mode_name(value);
  else
  if constexpr (std::is_same_v<T, ReactionDiffusionFrozenPlayback>) return reaction_diffusion_frozen_name(value);
  else
  if constexpr (std::is_same_v<T, LeniaSeed>) return lenia_seed_name(value);
  else
  if constexpr (std::is_same_v<T, LeniaDisplay>) return lenia_display_name(value);
  else
  if constexpr (std::is_same_v<T, LeniaAlpha>) return lenia_alpha_name(value);
  else
  if constexpr (std::is_same_v<T, SimulationFlowShape>) return simulation_flow_shape_name(value);
  else
  if constexpr (std::is_same_v<T, VideoDenoiseApplyTo>) return video_denoise_apply_to_name(value);
  else
  if constexpr (std::is_same_v<T, VideoDenoiseQuality>) return video_denoise_quality_name(value);
  else
  if constexpr (std::is_same_v<T, SharpenMode>) return sharpen_mode_name(value);
  else
  if constexpr (std::is_same_v<T, InkLinesColor>) return ink_lines_color_name(value);
  else
  if constexpr (std::is_same_v<T, DeflickerMotion>) return deflicker_motion_name(value);
  else
  if constexpr (std::is_same_v<T, SharpenRemove>) return sharpen_remove_name(value);
  else
  if constexpr (std::is_same_v<T, RefineMatteHints>) return refine_matte_hints_name(value);
  else
  if constexpr (std::is_same_v<T, RefineMatteView>) return refine_matte_view_name(value);
  else
  if constexpr (std::is_same_v<T, SeamlessBlendMode>) return seamless_blend_mode_name(value);
  else
  if constexpr (std::is_same_v<T, VignetteSource>) return vignette_source_name(value);
  else if constexpr (std::is_same_v<T, NanCleanupMethod>) return nan_cleanup_method_name(value);
  else if constexpr (std::is_same_v<T, VignetteDirection>) return vignette_direction_name(value);
  else if constexpr (std::is_same_v<T, SdfBlendMode>) return sdf_blend_mode_name(value);
  else
  if constexpr (std::is_same_v<T, SdfBlendColorSpace>) return sdf_blend_color_space_name(value);
  else
  if constexpr (std::is_same_v<T, SdfBlendOverlap>) return sdf_blend_overlap_name(value);
  else
  if constexpr (std::is_same_v<T, RemoveSmallDetailsMode>) return remove_small_details_mode_name(value);
  else
  if constexpr (std::is_same_v<T, RemoveSmallDetailsTarget>) return remove_small_details_target_name(value);
  else
  if constexpr (std::is_same_v<T, RemoveSmallDetailsSelection>) return remove_small_details_selection_name(value);
  else
  if constexpr (std::is_same_v<T, ColorSimplifyMode>) return color_simplify_mode_name(value);
  else
  if constexpr (std::is_same_v<T, MosaicMode>) return mosaic_mode_name(value);
  else if constexpr (halftone_mark_names<T>.size() > 0) return halftone_mark_name(value);
  else if constexpr (std::is_same_v<T, HalftoneShape>) {
    const auto index = static_cast<std::size_t>(value);
    return index < kHalftoneShapes.size() ? kHalftoneShapes[index] : std::string_view{};
  } else if constexpr (std::is_same_v<T, HalftoneChannel>) {
    const auto index = static_cast<std::size_t>(value);
    return index < kHalftoneChannels.size() ? kHalftoneChannels[index] : std::string_view{};
  }
  else if constexpr (std::is_same_v<T, EdgeSmoothingMode>) return edge_smoothing_mode_name(value);
  else
  if constexpr (std::is_same_v<T, ColorSimplifyOutput>) return color_simplify_output_name(value);
  else
  if constexpr (bevel_enum_names<T>.size() > 0) return bevel_enum_name(value);
  else
  if constexpr (stroke_fx_enum_names<T>.size() > 0) return stroke_fx_enum_name(value);
  else
  if constexpr (distance_fx_enum_names<T>.size() > 0) return distance_fx_enum_name(value);
  else
  if constexpr (curvature_fx_enum_names<T>.size() > 0) return curvature_fx_enum_name(value);
  else
  if constexpr (flood_fill_enum_names<T>.size() > 0) return flood_fill_enum_name(value);
  else
  if constexpr (std::is_same_v<T, SlopeBlurMode>) return slope_blur_mode_name(value);
  else if constexpr (std::is_same_v<T, TextureBlendMode>) return texture_blend_mode_name(value);
  else if constexpr (std::is_same_v<T, HeightBlendOperation>) return height_blend_operation_name(value);
  else if constexpr (std::is_same_v<T, StMapChannel>) return st_map_channel_name(value);
  else
  if constexpr (std::is_same_v<T, FocusBlurDepthUnit>) return focus_blur_depth_unit_name(value);
  else
  if constexpr (std::is_same_v<T, FocusBlurView>) return focus_blur_view_name(value);
  else
  if constexpr (std::is_same_v<T, FocusBlurBreathingEdge>) return focus_blur_breathing_edge_name(value);
  else
  if constexpr (std::is_same_v<T, RasterTransformEdge>) return raster_transform_edge_name(value);
  else
  if constexpr (std::is_same_v<T, PaintResampling>) return paint_resampling_name(value);
  else
  if constexpr (kaleidoscope_enum_names<T>.size() > 0) return kaleidoscope_enum_name(value);
  else
  if constexpr (coordinate_enum_names<T>.size() > 0) return coordinate_enum_name(value);
  else
  if constexpr (lens_enum_names<T>.size() > 0) return lens_enum_name(value);
  else
  if constexpr (corner_pin_enum_names<T>.size() > 0) return corner_pin_enum_name(value);
  else
  if constexpr (recursive_enum_names<T>.size() > 0) return recursive_enum_name(value);
  else
  if constexpr (slice_enum_names<T>.size() > 0) return slice_enum_name(value);
  else
  if constexpr (transition_enum_names<T>.size() > 0) return transition_enum_name(value);
  else
  if constexpr (dither_enum_names<T>.size() > 0) return dither_enum_name(value);
  else
  if constexpr (neighborhood_enum_names<T>.size() > 0) return neighborhood_enum_name(value);
  else
  if constexpr (std::is_same_v<T,MotionBlurMode>) return motion_blur_mode_name(value);
  else if constexpr (std::is_same_v<T,EffectGroupComposition>) return effect_group_composition_name(value);
  else if constexpr (std::is_same_v<T,EffectGroupInput>) return effect_group_input_name(value);
  else if constexpr (std::is_same_v<T,EffectWrapEdges>) return effect_wrap_edges_name(value);
  else if constexpr (std::is_same_v<T,RepeatMode>) return repeat_mode_name(value);
  else if constexpr (std::is_same_v<T,RepeatOutput>) return repeat_output_name(value);
  else if constexpr (std::is_same_v<T,RepeatDrawOrder>) return repeat_draw_order_name(value);
  else if constexpr (std::is_same_v<T,MotionBlurRendering>) return motion_blur_rendering_name(value);
  else if constexpr (std::is_same_v<T,EchoContent>) return echo_content_name(value);
  else if constexpr (std::is_same_v<T,ProjectedShadowEdge>) return projected_shadow_edge_name(value);
  else if constexpr (std::is_same_v<T,RadialBlurMode>) return radial_blur_mode_name(value);
  else if constexpr (std::is_same_v<T,BlendColorSpace>) return blend_color_space_name(value);
  else if constexpr (std::is_same_v<T,GradientMapSource>) return gradient_map_enum_name(value);
  else if constexpr (std::is_same_v<T,FilmGrainMapping>) return film_grain_mapping_name(value);
  else if constexpr (std::is_same_v<T,ChromaticAberrationChannels>) return chromatic_aberration_channels_name(value);
  else if constexpr(std::is_same_v<T,BlendMode>) return effect_blend_mode_name(value);
  else if constexpr(std::is_same_v<T,LightWrapSource> || std::is_same_v<T,LightWrapDirection> || std::is_same_v<T,LightWrapShape>)
    return light_wrap_enum_name(value);
  else if constexpr(std::is_same_v<T,ToneMode> || std::is_same_v<T,ToneMatte> || std::is_same_v<T,ToneMatteChannel> ||
      std::is_same_v<T,ToneColorMode> || std::is_same_v<T,ToneLightDirection>) return tone_enum_name(value);
  else if constexpr(std::is_same_v<T,SpeedLinesLayout> || std::is_same_v<T,SpeedLinesStyle> ||
      std::is_same_v<T,SpeedLinesPlacement> || std::is_same_v<T,SpeedLinesFrame> ||
      std::is_same_v<T,SpeedLinesGrowFrom>) return speed_lines_enum_name(value);
  else if constexpr(std::is_same_v<T,LensFlareSourceMode> || std::is_same_v<T,LensFlareShow> ||
      std::is_same_v<T,LensFlareDirtSource> || std::is_same_v<T,LensFlareFlickerStyle> ||
      std::is_same_v<T,LensFlareQuality> || std::is_same_v<T,LensFlareSurface>)
    return lens_flare_enum_name(value);
  else return noise_animation_enum_name(value);
}
template<class T> std::optional<T> effect_animation_enum_value(std::string_view value) {
  if constexpr (std::is_same_v<T,GradientStopInterpolation>) return parse_gradient_stop_interpolation(value);
  else if constexpr (std::is_same_v<T,SpectralInteraction>) return parse_spectral_interaction(value);
  else if constexpr (keyer_enum_names<T>.size()>0) return parse_keyer_enum<T>(value);
  else if constexpr (std::is_same_v<T,AutoGainMode>) return parse_auto_gain_mode(value);
  else if constexpr (std::is_same_v<T,ImageFieldChannel>) return parse_image_field_channel(value);
  else
  if constexpr (normal_map_enum_names<T>.size() > 0) return parse_normal_map_enum<T>(value);
  else if constexpr (std::is_same_v<T,LightColorMode>) return parse_light_color_mode(value);
  else if constexpr (std::is_same_v<T,ShadowSpace>) return parse_shadow_space(value);
  else if constexpr (contour_enum_names<T>.size() > 0) return parse_contour_enum<T>(value);
  else if constexpr (surface_map_enum_names<T>.size() > 0) return parse_surface_map_enum<T>(value);
  else
  if constexpr (std::is_same_v<T, TemporalBoundary>) return parse_temporal_boundary(value);
  else
  if constexpr (std::is_same_v<T, TemporalShiftUnits>) return parse_temporal_shift_units(value);
  else
  if constexpr (std::is_same_v<T, MorphologyEdgeQuality>) return parse_morphology_edge_quality(value);
  else
  if constexpr (std::is_same_v<T, MorphologyNeighborhood>) return parse_morphology_neighborhood(value);
  else
  if constexpr (mask_enum_names<T>.size() > 0) return parse_mask_enum<T>(value);
  else if constexpr (merge_enum_names<T>.size() > 0) return parse_merge_enum<T>(value);
  else if constexpr (object_image_enum_names<T>.size() > 0) return parse_object_image_enum<T>(value);
  else if constexpr (combine_channels_enum_names<T>.size() > 0) return parse_combine_channels_enum<T>(value);
  else
  if constexpr (databend_enum_names<T>.size() > 0) return parse_databend_enum<T>(value);
  else
  if constexpr (std::is_same_v<T, FragmentShiftMode>) return parse_fragment_shift_mode(value);
  else
  if constexpr (pixel_sort_enum_names<T>.size() > 0) return parse_pixel_sort_enum<T>(value);
  else
  if constexpr (channel_shuffle_enum_names<T>.size() > 0) return parse_channel_shuffle_enum<T>(value);
  else
  if constexpr (threshold_names<T>.size() > 0) return parse_threshold_name<T>(value);
  else
  if constexpr (std::is_same_v<T, PosterizeChannels>) return parse_posterize_channels(value);
  else
  if constexpr (std::is_same_v<T, InvertColorsChannels>) return parse_invert_colors_channels(value);
  else
  if constexpr (std::is_same_v<T, KuwaharaMode>) return parse_kuwahara_mode(value);
  else
  if constexpr (std::is_same_v<T, DisplayLayout> || std::is_same_v<T, DisplaySpace> || std::is_same_v<T, DisplaySampling>) return parse_display<T>(value);
  else
  if constexpr (std::is_same_v<T, CrosshatchInk> || std::is_same_v<T, CrosshatchTone> || std::is_same_v<T, CrosshatchDirection> || std::is_same_v<T, CrosshatchAnchoring> || std::is_same_v<T, CrosshatchMode> || std::is_same_v<T, CrosshatchBrushTexture>) return parse_crosshatch<T>(value);
  else
  if constexpr (std::is_same_v<T, ReactionDiffusionSeed>) return parse_reaction_diffusion_seed(value);
  else
  if constexpr (std::is_same_v<T, ReactionDiffusionMode>) return parse_reaction_diffusion_mode(value);
  else
  if constexpr (std::is_same_v<T, ReactionDiffusionFrozenPlayback>) return parse_reaction_diffusion_frozen(value);
  else
  if constexpr (std::is_same_v<T, LeniaSeed>) return parse_lenia_seed(value);
  else
  if constexpr (std::is_same_v<T, LeniaDisplay>) return parse_lenia_display(value);
  else
  if constexpr (std::is_same_v<T, LeniaAlpha>) return parse_lenia_alpha(value);
  else
  if constexpr (std::is_same_v<T, SimulationFlowShape>) return parse_simulation_flow_shape(value);
  else
  if constexpr (std::is_same_v<T, VideoDenoiseApplyTo>) return parse_video_denoise_apply_to(value);
  else
  if constexpr (std::is_same_v<T, VideoDenoiseQuality>) return parse_video_denoise_quality(value);
  else
  if constexpr (std::is_same_v<T, SharpenMode>) return parse_sharpen_mode(value);
  else
  if constexpr (std::is_same_v<T, InkLinesColor>) return parse_ink_lines_color(value);
  else
  if constexpr (std::is_same_v<T, DeflickerMotion>) return parse_deflicker_motion(value);
  else
  if constexpr (std::is_same_v<T, SharpenRemove>) return parse_sharpen_remove(value);
  else
  if constexpr (std::is_same_v<T, RefineMatteHints>) return parse_refine_matte_hints(value);
  else
  if constexpr (std::is_same_v<T, RefineMatteView>) return parse_refine_matte_view(value);
  else
  if constexpr (std::is_same_v<T, SeamlessBlendMode>) return parse_seamless_blend_mode(value);
  else
  if constexpr (std::is_same_v<T, VignetteSource>) return parse_vignette_source(value);
  else if constexpr (std::is_same_v<T, NanCleanupMethod>) return parse_nan_cleanup_method(value);
  else if constexpr (std::is_same_v<T, VignetteDirection>) return parse_vignette_direction(value);
  else if constexpr (std::is_same_v<T, SdfBlendMode>) return parse_sdf_blend_mode(value);
  else
  if constexpr (std::is_same_v<T, SdfBlendColorSpace>) return parse_sdf_blend_color_space(value);
  else
  if constexpr (std::is_same_v<T, SdfBlendOverlap>) return parse_sdf_blend_overlap(value);
  else
  if constexpr (std::is_same_v<T, RemoveSmallDetailsMode>) return parse_remove_small_details_mode(value);
  else
  if constexpr (std::is_same_v<T, RemoveSmallDetailsTarget>) return parse_remove_small_details_target(value);
  else
  if constexpr (std::is_same_v<T, RemoveSmallDetailsSelection>) return parse_remove_small_details_selection(value);
  else
  if constexpr (std::is_same_v<T, ColorSimplifyMode>) return parse_color_simplify_mode(value);
  else
  if constexpr (std::is_same_v<T, MosaicMode>) return parse_mosaic_mode(value);
  else if constexpr (halftone_mark_names<T>.size() > 0) return parse_halftone_mark<T>(value);
  else if constexpr (std::is_same_v<T, HalftoneShape>) return halftone_choice<HalftoneShape>(value, kHalftoneShapes);
  else if constexpr (std::is_same_v<T, HalftoneChannel>) return halftone_choice<HalftoneChannel>(value, kHalftoneChannels);
  else if constexpr (std::is_same_v<T, EdgeSmoothingMode>) return parse_edge_smoothing_mode(value);
  else
  if constexpr (std::is_same_v<T, ColorSimplifyOutput>) return parse_color_simplify_output(value);
  else
  if constexpr (bevel_enum_names<T>.size() > 0) return parse_bevel_enum<T>(value);
  else
  if constexpr (stroke_fx_enum_names<T>.size() > 0) return parse_stroke_fx_enum<T>(value);
  else
  if constexpr (distance_fx_enum_names<T>.size() > 0) return parse_distance_fx_enum<T>(value);
  else
  if constexpr (curvature_fx_enum_names<T>.size() > 0) return parse_curvature_fx_enum<T>(value);
  else
  if constexpr (flood_fill_enum_names<T>.size() > 0) return parse_flood_fill_enum<T>(value);
  else
  if constexpr (std::is_same_v<T, SlopeBlurMode>) return parse_slope_blur_mode(value);
  else if constexpr (std::is_same_v<T, TextureBlendMode>) return parse_texture_blend_mode(value);
  else if constexpr (std::is_same_v<T, HeightBlendOperation>) return parse_height_blend_operation(value);
  else if constexpr (std::is_same_v<T, StMapChannel>) return parse_st_map_channel(value);
  else
  if constexpr (std::is_same_v<T, FocusBlurDepthUnit>) return parse_focus_blur_depth_unit(value);
  else
  if constexpr (std::is_same_v<T, FocusBlurView>) return parse_focus_blur_view(value);
  else
  if constexpr (std::is_same_v<T, FocusBlurBreathingEdge>) return parse_focus_blur_breathing_edge(value);
  else
  if constexpr (std::is_same_v<T, RasterTransformEdge>) return parse_raster_transform_edge(value);
  else
  if constexpr (std::is_same_v<T, PaintResampling>) return parse_paint_resampling(value);
  else
  if constexpr (kaleidoscope_enum_names<T>.size() > 0) return parse_kaleidoscope_enum<T>(value);
  else
  if constexpr (coordinate_enum_names<T>.size() > 0) return parse_coordinate_enum<T>(value);
  else
  if constexpr (lens_enum_names<T>.size() > 0) return parse_lens_enum<T>(value);
  else
  if constexpr (corner_pin_enum_names<T>.size() > 0) return parse_corner_pin_enum<T>(value);
  else
  if constexpr (recursive_enum_names<T>.size() > 0) return parse_recursive_enum<T>(value);
  else
  if constexpr (slice_enum_names<T>.size() > 0) return parse_slice_enum<T>(value);
  else
  if constexpr (transition_enum_names<T>.size() > 0) return parse_transition_enum<T>(value);
  else
  if constexpr (dither_enum_names<T>.size() > 0) return parse_dither_enum<T>(value);
  else
  if constexpr (neighborhood_enum_names<T>.size() > 0) return parse_neighborhood_enum<T>(value);
  else
  if constexpr (std::is_same_v<T,MotionBlurMode>) return parse_motion_blur_mode(value);
  else if constexpr (std::is_same_v<T,EffectGroupComposition>) return parse_effect_group_composition(value);
  else if constexpr (std::is_same_v<T,EffectGroupInput>) return parse_effect_group_input(value);
  else if constexpr (std::is_same_v<T,EffectWrapEdges>) return parse_effect_wrap_edges(value);
  else if constexpr (std::is_same_v<T,RepeatMode>) return parse_repeat_mode(value);
  else if constexpr (std::is_same_v<T,RepeatOutput>) return parse_repeat_output(value);
  else if constexpr (std::is_same_v<T,RepeatDrawOrder>) return parse_repeat_draw_order(value);
  else if constexpr (std::is_same_v<T,MotionBlurRendering>) return parse_motion_blur_rendering(value);
  else if constexpr (std::is_same_v<T,EchoContent>) return parse_echo_content(value);
  else if constexpr (std::is_same_v<T,ProjectedShadowEdge>) return parse_projected_shadow_edge(value);
  else if constexpr (std::is_same_v<T,RadialBlurMode>) return parse_radial_blur_mode(value);
  else if constexpr (std::is_same_v<T,BlendColorSpace>) return parse_blend_color_space(value);
  else if constexpr (std::is_same_v<T,GradientMapSource>) return parse_gradient_map_enum<T>(value);
  else if constexpr (std::is_same_v<T,FilmGrainMapping>) return parse_film_grain_mapping(value);
  else if constexpr (std::is_same_v<T,ChromaticAberrationChannels>) return parse_chromatic_aberration_channels(value);
  else if constexpr(std::is_same_v<T,BlendMode>) return parse_effect_blend_mode(value);
  else if constexpr(std::is_same_v<T,LightWrapSource>) return parse_light_wrap_source(value);
  else if constexpr(std::is_same_v<T,LightWrapDirection>) return parse_light_wrap_direction(value);
  else if constexpr(std::is_same_v<T,LightWrapShape>) return parse_light_wrap_shape(value);
  else if constexpr(std::is_same_v<T,ToneMode> || std::is_same_v<T,ToneMatte> || std::is_same_v<T,ToneMatteChannel> ||
      std::is_same_v<T,ToneColorMode> || std::is_same_v<T,ToneLightDirection>) return parse_tone_enum<T>(value);
  else if constexpr(std::is_same_v<T,SpeedLinesLayout> || std::is_same_v<T,SpeedLinesStyle> ||
      std::is_same_v<T,SpeedLinesPlacement> || std::is_same_v<T,SpeedLinesFrame> ||
      std::is_same_v<T,SpeedLinesGrowFrom>) return parse_speed_lines_enum<T>(value);
  else if constexpr(std::is_same_v<T,LensFlareSourceMode> || std::is_same_v<T,LensFlareShow> ||
      std::is_same_v<T,LensFlareDirtSource> || std::is_same_v<T,LensFlareFlickerStyle> ||
      std::is_same_v<T,LensFlareQuality> || std::is_same_v<T,LensFlareSurface>)
    return parse_lens_flare_enum<T>(value);
  else return noise_animation_enum_value<T>(value);
}

inline bool valid_effect_animation_value(const EffectEntry& effect, std::string_view field,
                                        const AnimationValue& value) {
  if ((effect.type == EffectType::path_blur && field == kPathBlurGuideField) ||
      (effect.type == EffectType::lens_blur && field == "lens.source") ||
      (effect.type == EffectType::fx_reference && field == "fx_reference.source") ||
      (effect.type == EffectType::object_image && field == "object_image.source") ||
      (uses_texture_source(effect.type) && field == texture_source_property(effect.type)) ||
      (effect.type == EffectType::st_map && field == "st_map.source_object") ||
      (effect.type == EffectType::focus_blur && (field == "focus_blur.depth_source" || field == "focus_blur.aperture_source")) ||
      (effect.type==EffectType::delta_keyer && (field=="delta_keyer.clean_plate" || field=="delta_keyer.solid_source" || field=="delta_keyer.garbage_source")) ||
      (effect.type == EffectType::surface_map && (field == "surface_map.source_object" || field == "surface_map.reflection_object")) ||
      (effect.type == EffectType::light_wrap && (field == "light_wrap.source_object" || field == "light_wrap.point_object")) ||
      (effect.type == EffectType::tone && (field == "tone.matte_source" || field == "tone.light_point")) ||
      (effect.type == EffectType::refine_matte && (field == kRefineMatteKeepSource || field == kRefineMatteRemoveSource)) ||
      (effect.type == EffectType::vignette && field == "vignette.source_object") ||
      (effect.type == EffectType::speed_lines && (field == "speed_lines.center_object" || field == "speed_lines.path_object")) ||
      (effect.type == EffectType::lens_flare && (field == "lens_flare.light_object" || field == "lens_flare.dirt_image" ||
                                                 parse_lens_flare_occluder_field(field) ||
                                                 lens_flare_element_image_field(field))) ||
      (effect.type == EffectType::mask && field == "mask.source") ||
      (effect.type == EffectType::slice && field == "slice.source") ||
      (effect.type == EffectType::coordinate_space && field == "coordinate_space.source") ||
      (effect.type == EffectType::transition &&
       (field == "transition.shape_source" || field == "transition.luma_source"))) {
    const auto* id = std::get_if<std::string>(&value);
    return id && (id->empty() || is_uuid_v7(*id));
  }
  if (effect.type == EffectType::halftone && field == "halftone.shape") {
    const auto* text = std::get_if<std::string>(&value);
    const auto shape = text ? halftone_choice<HalftoneShape>(*text, kHalftoneShapes) : std::nullopt;
    return shape && halftone_fx_shape_allowed(*shape);
  }
  return visit_effect_animation_field(effect,field,[&](const auto& member,double low,double high) {
    using T=std::remove_cvref_t<decltype(member)>;
    if constexpr (std::is_enum_v<T>) {
      const auto* text=std::get_if<std::string>(&value);
      return text && effect_animation_enum_value<T>(*text).has_value();
    } else if constexpr (std::is_same_v<T,std::string>) {
      // Free text (Halftone characters and font names), Step keyed.
      const auto* text=std::get_if<std::string>(&value);
      if (!text) return false;
      if (field == "halftone.characters") return valid_halftone_characters(*text);
      return valid_halftone_font_name(*text, field == "halftone.font_style");
    } else if constexpr (std::is_same_v<T,bool>) return std::holds_alternative<bool>(value);
    else if constexpr (std::is_integral_v<T>) {
      const auto* integer=std::get_if<std::int64_t>(&value);
      return integer && *integer>=low && *integer<=high;
    } else if constexpr (std::is_same_v<T,Color>) {
      const auto* color=std::get_if<Color>(&value); return color && valid_color(*color);
    } else {
      const auto* number=std::get_if<double>(&value);
      return number && std::isfinite(*number); // Numeric spline overshoot is sample-clamped.
    }
  });
}
} // namespace vecto::core
