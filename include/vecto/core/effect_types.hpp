#pragma once
#include <cstdint>

namespace vecto::core {
enum class EffectType : std::uint8_t {
  gaussian_blur,
  high_pass,
  lens_blur,
  directional_blur,
  flow_blur,
  crosshatch,
  path_blur,
  radial_blur,
  drop_shadow,
  projected_shadow,
  inner_shadow,
  outer_glow,
  exponential_glow,
  bloom,
  halation,
  streaks,
  light_rays,
  spectral_refraction,
  inner_glow,
  hue_saturation_luminance,
  brightness_contrast_gamma,
  levels,
  curves,
  hsv_curves,
  auto_gain,
  film_grain,
  noise,
  noise_deform,
  pixelate,
  mosaic,
  erode_dilate,
  chromatic_aberration,
  neighborhood_filter,
  echo,
  motion_blur,
  group,
  dither,
  color_palette,
  transition,
  slice,
  kaleidoscope,
  coordinate_space,
  recursive_repeat,
  transform,
  corner_pin,
  lens_distortion,
  swirl,
  channel_shuffle,
  unmultiply,
  gradient_map,
  normal_map,
  st_map,
  slope_blur,
  texture_blend,
  surface_map,
  fragment_shift,
  databend,
  pixel_sort,
  bevel_emboss,
  contour_lines,
  mask,
  temporal_shift,
  datamosh,
  organic_flow,
  ink_bleed,
  reaction_diffusion,
  rain_drops,
  posterize,
  threshold,
  invert_colors,
  kuwahara,
  color_simplify,
  remove_small_details,
  edge_smoothing,
  color_replace,
  color_overlay,
  temperature_tint,
  shadows_highlights,
  delta_keyer,
  sdf_blend,
  vignette,
  light_wrap,
  tone, speed_lines,
  lens_flare,
  sharpen, seamless_blend, refine_matte, step,  // step: FX Repeat Step, a settings-free container
  ocio_color_space, ocio_file, ocio_look, ocio_display, ocio_cdl,
  video_denoise, display, compression_cleanup, ink_lines, deflicker,
  round_corners,  // Rounds alpha silhouette corners like the Rounding modifier
  focus_blur,  // Depth of Field (depth-pass defocus), docs/features/depth-of-field.md
  fx_baker,  // FX Baker: a root-level stored-result item, never inside an FX Group
  fx_reference,
  fx_graph,  // FX Graph: filters as nodes of an image graph (docs/features/fx-graph.md)
  merge,     // Merge: an FX Graph node blending a Front image over a Back image
  lenia,     // Lenia: continuous cellular automata grown from the source (docs/features/lenia.md)
  fx_repeat, // Repeat End: an FX Graph node closing a Repeat zone (docs/features/fx-graph.md, section 17)
  fx_switch, // Switch: an FX Graph node passing one of its image inputs on
  combine_channels,  // Combine Channels: a graph node packing one channel of each of four images
  stroke,    // Stroke: outlines the alpha silhouette with a color, gradient or pattern band
  distance,  // Distance: a gray ramp of the distance from the input's edge (texture-maps.md section 5)
  curvature, // Curvature: convex/concave bending of a height or normal map (texture-maps.md section 3)
  ambient_occlusion,  // Ambient Occlusion: horizon occlusion of a height map (texture-maps.md section 4)
  flood_fill,  // Flood Fill: one value per separate shape of the input (texture-maps.md section 6)
  // Object graph image sources (docs/features/procedural-materials.md, section 4.1): node
  // members only, never in a stack or an FX Graph.
  rasterize,     // Rasterize: draws the geometry wired into it with its own fills
  object_image,  // Object Image: a document object drawn as an image, before or after its FX
  rasterize_attribute,  // Rasterize Attribute: each curve filled with one of its named attributes
  // Set Appearance (docs/features/node-graphs.md): the member of a geometry node that holds the
  // fills and strokes its geometry is drawn with. It is never drawn as an image.
  set_appearance,
  nan_cleanup,  // NaN Cleanup: repairs NaN/Inf pixels from render engines (live-effects.md)
  halftone,     // Halftone: a screen of marks, characters or shapes sized by tone (live-effects.md)
  unknown
};

enum class EffectCategory : std::uint8_t {
  blur, light_and_shadow, color, keying, deform, texture, stylize, unknown
};
} // namespace vecto::core
