#pragma once

#include "vecto/core/appearance.hpp"

#include <QtCore/QString>

namespace vecto::ui::windows {

// Title of the first group on an FX's settings page. The page's shared rows
// (radius, offsets, color) sit under it; bodies add their later groups.
[[nodiscard]] inline QString fx_settings_title(core::EffectType type) {
  if (core::is_ocio_effect(type)) return QStringLiteral("Color Management");
  using core::EffectType;
  switch (type) {
    case EffectType::high_pass: return QStringLiteral("High Pass");
    case EffectType::gaussian_blur: case EffectType::lens_blur: case EffectType::radial_blur:
      return QStringLiteral("Blur");
    case EffectType::flow_blur: return QStringLiteral("Flow");
    case EffectType::display: return QStringLiteral("Display Pattern");
    case EffectType::crosshatch: return QStringLiteral("Strokes");
    case EffectType::directional_blur: return QStringLiteral("Direction");
    case EffectType::path_blur: return QStringLiteral("Guide");
    case EffectType::motion_blur: return QStringLiteral("Motion");
    case EffectType::video_denoise: return QStringLiteral("Video Denoise");
    case EffectType::compression_cleanup: return QStringLiteral("Compression Cleanup");
    case EffectType::ink_lines: return QStringLiteral("Ink Lines");
    case EffectType::deflicker: return QStringLiteral("Deflicker");
    case EffectType::nan_cleanup: return QStringLiteral("NaN Cleanup");
    case EffectType::fx_baker: return QStringLiteral("FX Baker");
    case EffectType::sharpen: return QStringLiteral("Sharpen");
    case EffectType::round_corners: return QStringLiteral("Round Corners");
    case EffectType::stroke: return QStringLiteral("Stroke");
    case EffectType::distance: return QStringLiteral("Distance");
    case EffectType::curvature: return QStringLiteral("Curvature");
    case EffectType::ambient_occlusion: return QStringLiteral("Ambient Occlusion");
    case EffectType::flood_fill: return QStringLiteral("Flood Fill");
    case EffectType::drop_shadow: case EffectType::projected_shadow: return QStringLiteral("Shadow");
    case EffectType::inner_shadow: return QStringLiteral("Inner Shadow");
    case EffectType::outer_glow: case EffectType::exponential_glow: return QStringLiteral("Glow");
    case EffectType::inner_glow: return QStringLiteral("Inner Glow");
    case EffectType::bevel_emboss: return QStringLiteral("Bevel");
    case EffectType::tone: return QStringLiteral("Tone");
    case EffectType::bloom: return QStringLiteral("Bloom");
    case EffectType::light_rays: return QStringLiteral("Rays");
    case EffectType::streaks: return QStringLiteral("Streaks");
    case EffectType::halation: return QStringLiteral("Halation");
    case EffectType::light_wrap: return QStringLiteral("Source");
    case EffectType::chromatic_aberration: return QStringLiteral("Channel Split");
    case EffectType::hue_saturation_luminance: case EffectType::brightness_contrast_gamma:
      return QStringLiteral("Adjustment");
    case EffectType::levels: return QStringLiteral("Levels");
    case EffectType::curves: return QStringLiteral("Curves");
    case EffectType::shadows_highlights: return QStringLiteral("Shadows / Highlights");
    case EffectType::temperature_tint: return QStringLiteral("White Balance");
    case EffectType::hsv_curves: return QStringLiteral("Curve");
    case EffectType::auto_gain: return QStringLiteral("Range");
    case EffectType::gradient_map: return QStringLiteral("Mapping");
    case EffectType::color_replace: return QStringLiteral("Colors");
    case EffectType::color_overlay: return QStringLiteral("Overlay");
    case EffectType::posterize: return QStringLiteral("Posterize");
    case EffectType::threshold: return QStringLiteral("Threshold");
    case EffectType::invert_colors: return QStringLiteral("Invert Colors");
    case EffectType::channel_shuffle: return QStringLiteral("Channel Routing");
    case EffectType::transform: return QStringLiteral("Transform");
    case EffectType::merge: return QStringLiteral("Merge");
    case EffectType::fx_repeat: return QStringLiteral("Repeat");
    case EffectType::fx_switch: return QStringLiteral("Switch");
    case EffectType::object_image: return QStringLiteral("Object Image");
    case EffectType::combine_channels: return QStringLiteral("Combine Channels");
    case EffectType::rasterize: return QStringLiteral("Rasterize");
    case EffectType::rasterize_attribute: return QStringLiteral("Rasterize Attribute");
    case EffectType::set_appearance: return QStringLiteral("Set Appearance");
    case EffectType::corner_pin: return QStringLiteral("Corners");
    case EffectType::swirl: return QStringLiteral("Swirl");
    case EffectType::lens_distortion: return QStringLiteral("Lens");
    case EffectType::noise_deform: return QStringLiteral("Displacement");
    case EffectType::coordinate_space: return QStringLiteral("Mapping");
    case EffectType::kaleidoscope: return QStringLiteral("Pattern");
    case EffectType::recursive_repeat: return QStringLiteral("Repetition");
    case EffectType::slice: return QStringLiteral("Slices");
    case EffectType::organic_flow: return QStringLiteral("Flow");
    case EffectType::refine_matte: return QStringLiteral("Hints");
    case EffectType::unmultiply: return QStringLiteral("Remove Background");
    case EffectType::seamless_blend: return QStringLiteral("Blend");
    case EffectType::erode_dilate: return QStringLiteral("Shape");
    case EffectType::edge_smoothing: return QStringLiteral("Smoothing");
    case EffectType::vignette: return QStringLiteral("Vignette");
    case EffectType::sdf_blend: return QStringLiteral("Fusion");
    case EffectType::transition: return QStringLiteral("Transition");
    case EffectType::echo: return QStringLiteral("Echo");
    case EffectType::temporal_shift: return QStringLiteral("Time");
    case EffectType::kuwahara: return QStringLiteral("Painterly");
    case EffectType::remove_small_details: return QStringLiteral("Small Detail Cleanup");
    case EffectType::color_simplify: return QStringLiteral("Simplification");
    case EffectType::contour_lines: return QStringLiteral("Contours");
    case EffectType::neighborhood_filter: return QStringLiteral("Kernel");
    case EffectType::reaction_diffusion: return QStringLiteral("Reaction Diffusion");
    case EffectType::lenia: return QStringLiteral("Lenia");
    case EffectType::ink_bleed: return QStringLiteral("Bleed");
    case EffectType::speed_lines: return QStringLiteral("Speed Lines");
    case EffectType::rain_drops: return QStringLiteral("Weather");
    case EffectType::lens_flare: return QStringLiteral("Lens Flare");
    case EffectType::film_grain: return QStringLiteral("Grain");
    case EffectType::noise: return QStringLiteral("Noise");
    case EffectType::slope_blur: return QStringLiteral("Slope Blur");
    case EffectType::texture_blend: return QStringLiteral("Texture Blend");
    case EffectType::st_map: return QStringLiteral("UV Mapping");
    case EffectType::focus_blur: return QStringLiteral("Lens");
    case EffectType::surface_map: return QStringLiteral("Surface");
    case EffectType::normal_map: return QStringLiteral("Normals");
    case EffectType::mosaic: return QStringLiteral("Tiles");
    case EffectType::halftone: return QStringLiteral("Marks");
    case EffectType::pixelate: return QStringLiteral("Pixels");
    case EffectType::dither: return QStringLiteral("Dither");
    case EffectType::color_palette: return QStringLiteral("Palette");
    case EffectType::fragment_shift: return QStringLiteral("Fragments");
    case EffectType::pixel_sort: return QStringLiteral("Sort");
    case EffectType::databend: return QStringLiteral("Damage");
    case EffectType::datamosh: return QStringLiteral("Temporal Damage");
    default: return QStringLiteral("FX Settings");
  }
}

}  // namespace vecto::ui::windows
