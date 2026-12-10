#include "effect_catalog.hpp"
namespace vecto::core {
bool EffectProperties::has_components() const noexcept {
  if (reaction_diffusion || lenia) return true;
  if (delta_keyer || keyer_clean_plate || keyer_solid_source || keyer_garbage_source) return true;
  if (ocio || slope_blur || texture_blend || texture_source) return true;
  if (distance || distance_falloff) return true;
  if (curvature) return true;
  if (ambient_occlusion) return true;
  if (flood_fill) return true;
  if (auto_gain || auto_gain_remap || hsv || hsv_curve || corner_pin || lens_distortion || swirl || swirl_remap) return true;
  if (organic_flow || organic_flow_noise || organic_flow_noise_settings || organic_source_remap || ink_bleed) return true;
#define LIGHT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH, APPLIES) if (MEMBER) return true;
#include "vecto/core/light_effect_fields.inc"
#undef LIGHT_FIELD
  return shadows_highlights || color_replace || temperature_tint || unmultiply_color || overlay_color || gradient_map || lens || lens_source || mask || mask_source || mask_target || shadow_offset_x || shadow_offset_y || noise_deform_amount_x || noise_deform_amount_y || noise_deform_settings ||
      levels_channel || curve_channel || reset_all_curves || echo_profile || transition || slice || kaleidoscope || coordinate_space || recursive_repeat || coordinate_space_source || temporal_shift || datamosh || transform || merge || morphology || channel_shuffle || posterize || threshold || invert_colors || kuwahara || sharpen || round_corners || stroke || video_denoise || fx_baker || compression_cleanup || ink_lines || deflicker || nan_cleanup || flow_blur ||crosshatch || display || seamless_blend || sdf_blend || vignette || vignette_source || color_simplify || remove_small_details || edge_smoothing || mosaic || bevel || bevel_profile || slice_source ||
      transition_noise || transition_noise_settings || transition_shape_source || transition_luma_source ||
      texture_noise || texture_noise_settings || texture_stops || texture_stop || texture_colorize ||
      ramp_arrangement || ramp_interpolation || ramp_longest_hue_route || ramp_sampling || ramp_sample_count ||
      contour || contour_remap || contour_stops || contour_stop || fragment_shift || databend || pixel_sort || normal_map ||
      fx_reference_source || object_image || object_image_source || combine_channels || st_map || st_map_source || focus_blur || focus_blur_source ||
      surface_map || spectral_refraction || surface_source || surface_reflection_source || surface_response ||
      light_wrap || light_wrap_source || light_wrap_point || light_wrap_falloff || morphology_profile || tone || tone_matte_source || tone_light_point ||
      speed_lines || speed_lines_center || speed_lines_path || lens_flare || lens_flare_light || lens_flare_dirt_image || lens_flare_element ||
      lens_flare_elements || lens_flare_group || lens_flare_occluders || lens_flare_occluder || rain_drops || refine_matte || refine_matte_keep || refine_matte_remove ||
      halftone || halftone_shapes;
}
bool is_light_effect(EffectType type) noexcept {
  return supports_shadow_offset(type) || is_radiance_effect(type) ||
      type == EffectType::outer_glow || type == EffectType::inner_glow;
}
bool is_color_effect(EffectType type) noexcept {
  return type == EffectType::hue_saturation_luminance || type == EffectType::brightness_contrast_gamma ||
      type == EffectType::levels || type == EffectType::curves || type == EffectType::hsv_curves;
}
namespace {
bool is_stylize_effect(EffectType type) noexcept {
  return type == EffectType::erode_dilate || type == EffectType::transition || type == EffectType::dither ||
      type == EffectType::mosaic || type == EffectType::pixelate || type == EffectType::neighborhood_filter || type == EffectType::high_pass || type == EffectType::crosshatch || type == EffectType::display || type == EffectType::kuwahara || type == EffectType::sharpen || type == EffectType::video_denoise || type == EffectType::compression_cleanup || type == EffectType::nan_cleanup || type == EffectType::ink_lines || type == EffectType::deflicker || type == EffectType::seamless_blend || type == EffectType::sdf_blend || type == EffectType::color_simplify || type == EffectType::remove_small_details || type == EffectType::edge_smoothing ||
      type == EffectType::chromatic_aberration || type == EffectType::pixel_sort || type == EffectType::databend ||
      type == EffectType::light_wrap || type == EffectType::tone || type == EffectType::speed_lines ||
      type == EffectType::lens_flare || type == EffectType::round_corners || type == EffectType::halftone;
}
}
EffectCategory effect_category(EffectType value) noexcept {
  if (value == EffectType::texture_blend || value == EffectType::distance) return EffectCategory::texture;
  if (value == EffectType::curvature) return EffectCategory::texture;
  if (value == EffectType::ambient_occlusion) return EffectCategory::texture;
  if (value == EffectType::flood_fill) return EffectCategory::texture;
  if (is_ocio_effect(value)) return EffectCategory::color;
  if (value == EffectType::vignette) return EffectCategory::color;
  if (value == EffectType::delta_keyer || value == EffectType::refine_matte) return EffectCategory::keying;
  if (value == EffectType::st_map) return EffectCategory::deform;
  if (value == EffectType::corner_pin || value == EffectType::swirl) return EffectCategory::deform;
  if (value == EffectType::gaussian_blur || value == EffectType::lens_blur ||
      value == EffectType::focus_blur || value == EffectType::slope_blur ||
      value == EffectType::flow_blur || value == EffectType::directional_blur || value == EffectType::path_blur ||
      value == EffectType::radial_blur || value == EffectType::motion_blur)
    return EffectCategory::blur;
  if (is_light_effect(value) || value == EffectType::bevel_emboss || value == EffectType::stroke)
    return EffectCategory::light_and_shadow;
  if (is_color_effect(value) || value == EffectType::color_replace || value == EffectType::color_overlay || value == EffectType::shadows_highlights || value == EffectType::temperature_tint || value == EffectType::auto_gain || value == EffectType::color_palette || value == EffectType::channel_shuffle || value == EffectType::unmultiply || value == EffectType::gradient_map || value == EffectType::posterize || value == EffectType::threshold || value == EffectType::invert_colors) return EffectCategory::color;
  if (value == EffectType::organic_flow || value == EffectType::noise_deform || value == EffectType::slice || value == EffectType::kaleidoscope || value == EffectType::coordinate_space || value == EffectType::recursive_repeat || value == EffectType::transform || value == EffectType::lens_distortion || value == EffectType::fragment_shift) return EffectCategory::deform;
  if (value == EffectType::film_grain || value == EffectType::noise || value == EffectType::normal_map || value == EffectType::surface_map || value == EffectType::rain_drops) return EffectCategory::texture;
  if (value == EffectType::reaction_diffusion || value == EffectType::lenia) return EffectCategory::stylize;
  if (is_stylize_effect(value) || value == EffectType::echo || value == EffectType::temporal_shift || value == EffectType::datamosh || value == EffectType::ink_bleed || value == EffectType::contour_lines) return EffectCategory::stylize;
  return EffectCategory::unknown;
}
std::string_view effect_category_name(EffectCategory value) noexcept {
  switch (value) {
    case EffectCategory::blur: return "Blur";
    case EffectCategory::light_and_shadow: return "Light & Shadow";
    case EffectCategory::color: return "Color";
    case EffectCategory::keying: return "Keying";
    case EffectCategory::deform: return "Deform";
    case EffectCategory::texture: return "Texture";
    case EffectCategory::stylize: return "Stylize";
    case EffectCategory::unknown: return "Other";
  }
  return "Other";
}
std::string_view radial_blur_mode_name(RadialBlurMode value) noexcept { return value == RadialBlurMode::zoom ? "zoom" : "spin"; }
std::optional<RadialBlurMode> parse_radial_blur_mode(std::string_view value) noexcept {
  if (value == "spin") return RadialBlurMode::spin;
  if (value == "zoom") return RadialBlurMode::zoom;
  return std::nullopt;
}
std::string_view film_grain_mapping_name(FilmGrainMapping value) noexcept { return value == FilmGrainMapping::canvas ? "canvas" : "object"; }
std::optional<FilmGrainMapping> parse_film_grain_mapping(std::string_view value) noexcept {
  if (value == "object") return FilmGrainMapping::object;
  if (value == "canvas") return FilmGrainMapping::canvas;
  return std::nullopt;
}
std::string_view effect_blend_mode_name(EffectBlendMode value) noexcept { return blend_mode_name(value); }
std::optional<EffectBlendMode> parse_effect_blend_mode(std::string_view value) noexcept {
  const auto parsed = parse_blend_mode(value);
  return parsed && is_public_blend_mode(*parsed) ? parsed : std::nullopt;
}
} // namespace vecto::core
