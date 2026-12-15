#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"

namespace vecto::core {
// Inspect the entire authored snapshot, including hidden/referenced branches and
// disabled layers (which animation can enable). Unknown kinds stay ordered.
// This proves frame independence, not identical output at different times.
inline bool playback_independent_frames(const Document& document) {
  if (!document.physics.rigid_bodies().empty() || !document.physics.ropes().empty() || !document.physics.fluids().empty() ||
      !document.physics.physics_forces().empty() || !document.physics.physics_constraints().empty()) return false;
  // Immutable stills are independent; video needs isolated exact samplers before
  // concurrent evaluations may bypass its shared interactive/output decoder.
  // glTF final rendering shares a bounded GPU admission ledger: keep its warmup
  // in the existing ordered lane instead of spawning one engine per CPU worker.
  for (const auto& image : document.raster.images())
    if (image.gltf || (image.video && image.video_source && !image.video_source->supports_parallel_cache())) return false;
  const auto independent_layers = [](const std::vector<FieldAssignment>& layers) {
    for (const auto& layer : layers) switch (layer.kind) {
      case FieldLayerKind::source: case FieldLayerKind::group:
      case FieldLayerKind::remap: case FieldLayerKind::rescale:
      case FieldLayerKind::math: case FieldLayerKind::clamp:
      case FieldLayerKind::invert: break;
      default: return false; // Echo and unknown layer kinds need ordered history.
    }
    return true;
  };
  for (const auto& modifier : document.generate_modifiers()) {
    switch (modifier.kind) {
      case GenerateModifierKind::path_offset: case GenerateModifierKind::path_outline:
      case GenerateModifierKind::grid_split: case GenerateModifierKind::resampler:
      case GenerateModifierKind::rounding: case GenerateModifierKind::trim:
      case GenerateModifierKind::vertex_bevel: case GenerateModifierKind::overlap_trim:
      case GenerateModifierKind::bezier_handles:
      case GenerateModifierKind::symmetry: case GenerateModifierKind::cloner:
      case GenerateModifierKind::packing: case GenerateModifierKind::circle_packing: case GenerateModifierKind::puzzle:
      case GenerateModifierKind::halftone: case GenerateModifierKind::image_trace: break;
      case GenerateModifierKind::speed_lines: case GenerateModifierKind::repeat: case GenerateModifierKind::repeat_step:
      case GenerateModifierKind::transform: break;
      default: return false;
    }
    if (!independent_layers(modifier.field_assignments)) return false;
  }
  for (const auto& bend : document.bends())
    if (!independent_layers(bend.field_assignments)) return false;
  for (const auto& primitive : document.primitives())
    if (!independent_layers(primitive.field_assignments)) return false;
  for (const auto& text : document.texts())
    if (!independent_layers(text.field_assignments)) return false;
  for (const auto& image : document.raster.images())
    if (!independent_layers(image.field_assignments)) return false;
  for (const auto& group : document.groups())
    if (!independent_layers(group.layout_fields)) return false;
  for (const auto& field : document.fields()) switch (field.kind) {
    case FieldKind::linear: case FieldKind::radial: case FieldKind::ellipse:
    case FieldKind::rectangle: case FieldKind::path: case FieldKind::noise:
    case FieldKind::random: case FieldKind::selection_set: case FieldKind::index: case FieldKind::time:
    case FieldKind::paint: break;
    default: return false; // Media and unknown sources retain their ordered lane.
  }
  for (const auto& effector : document.effectors()) {
    switch (effector.kind) {
      case EffectorKind::plain: case EffectorKind::random: case EffectorKind::step:
      case EffectorKind::shader: case EffectorKind::target: case EffectorKind::spline:
      case EffectorKind::delete_members: break;
      default: return false; // Probe/media consumers require a separate contract.
    }
    if (!independent_layers(effector.fields)) return false;
  }
  for (const auto& style : document.appearance.style_definitions()) for (const auto& effect : style.effects) {
    switch (effect.type) {
      case EffectType::high_pass: case EffectType::mask: case EffectType::gaussian_blur: case EffectType::directional_blur:
      case EffectType::path_blur: case EffectType::radial_blur:
      case EffectType::drop_shadow: case EffectType::projected_shadow:
      case EffectType::inner_shadow: case EffectType::outer_glow: case EffectType::inner_glow:
    case EffectType::exponential_glow:
    case EffectType::bloom:
    case EffectType::halation:
    case EffectType::streaks:
    case EffectType::light_rays:
      case EffectType::hue_saturation_luminance: case EffectType::brightness_contrast_gamma:
      case EffectType::levels: case EffectType::curves: case EffectType::hsv_curves: case EffectType::film_grain:
      case EffectType::noise_deform: case EffectType::pixelate: case EffectType::mosaic: case EffectType::chromatic_aberration:
      case EffectType::erode_dilate: case EffectType::neighborhood_filter: case EffectType::group:
      case EffectType::dither: case EffectType::color_palette: case EffectType::posterize: case EffectType::threshold:
      case EffectType::ocio_color_space: case EffectType::ocio_file: case EffectType::ocio_look:
    case EffectType::ocio_display: case EffectType::ocio_cdl:
    case EffectType::invert_colors:
      case EffectType::kuwahara: case EffectType::sharpen: case EffectType::display: case EffectType::crosshatch: case EffectType::flow_blur: case EffectType::compression_cleanup: case EffectType::seamless_blend: case EffectType::sdf_blend:
      case EffectType::color_replace: case EffectType::color_overlay: case EffectType::shadows_highlights: case EffectType::temperature_tint: case EffectType::delta_keyer:
      case EffectType::refine_matte: case EffectType::round_corners: case EffectType::stroke: case EffectType::distance:
      case EffectType::curvature:
      case EffectType::ambient_occlusion:
      case EffectType::flood_fill: break;
      // Its history is the previous source frame, filtered afresh each time;
      // no result carries from frame to frame, so any frame stands alone.
      case EffectType::video_denoise: case EffectType::color_simplify: case EffectType::ink_lines: case EffectType::deflicker:
      case EffectType::nan_cleanup: break;
      // A stored frame stands alone; the entries it replaces are checked as usual.
      case EffectType::fx_baker: break;
      // Boil and Travel are pure functions of the frame.
      case EffectType::speed_lines: break;
      // Glyph cycling is a pure function of the frame time.
      case EffectType::halftone: break;
      // Its simulation replays deterministically from the start for any frame.
      case EffectType::rain_drops: break;
      // A flare is a function of the sampled frame and its light position.
      case EffectType::lens_flare: break;
      default: return false; // Echo, Motion Blur and unknown FX remain ordered.
    }
    if (!independent_layers(effect.fields)) return false;
  }
  return true;
}
} // namespace vecto::core
