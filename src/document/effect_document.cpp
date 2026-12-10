#include "vecto/core/document.hpp"
#include "vecto/core/object_capabilities.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/effect_defaults.hpp"
#include "vecto/core/lens_blur_presets.hpp"
#include "vecto/core/point_population.hpp"
#include "effect_catalog.hpp"
#include "vecto/core/spectral_refraction_edit.hpp"
#include "vecto/core/lens_flare_edit.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

constexpr std::size_t append_index = static_cast<std::size_t>(-1);

std::size_t insertion_index(std::size_t requested, std::size_t size) noexcept {
  return requested == append_index ? size : std::min(requested, size);
}

template <class D> match_const_t<D, StyleDefinitionIntent>* resolve_definition(
    D& document, const Uuid& style_or_definition) noexcept {
  if (auto* definition = find_in<StyleDefinitionIntent>(document, style_or_definition))
    return definition;
  if (const auto* tag = document.appearance.find_style_tag(style_or_definition))
    return find_in<StyleDefinitionIntent>(document, tag->definition);
  return nullptr;
}

// The objects drawing the FX of `owner`: a Style definition's owners, or `owner` itself
// when it is the object whose graph holds the FX (graph_effects.hpp).
std::vector<Uuid> effect_list_owners(const Document& document, const Uuid& owner) {
  if (document.appearance.find_style_definition(owner)) return document.appearance.style_owners(owner);
  return {owner};
}

bool owners_editable(const Document& document, const Uuid& definition) noexcept {
  return std::ranges::none_of(effect_list_owners(document, definition), [&](const Uuid& owner) {
    return document.effective_lock(owner, LockScope::hierarchy);
  });
}

std::vector<SplineProfilePoint> identity_curve(
    Uuid first = make_uuid_v7(), Uuid last = make_uuid_v7()) {
  return {{std::move(first), 0.0, 0.0, {}, {1.0 / 3.0, 1.0 / 3.0}},
          {std::move(last), 1.0, 1.0, {-1.0 / 3.0, -1.0 / 3.0}, {}}};
}

std::int32_t effect_seed(const Uuid& id) noexcept {
  std::uint32_t hash = 2166136261U;
  for (const unsigned char byte : id.text()) {
    hash ^= byte;
    hash *= 16777619U;
  }
  return static_cast<std::int32_t>(hash & 0x7fffffffU);
}

#include "effect_profile_validation.inc"
#include "effect_chromatic_properties.inc"
#include "echo_properties.inc"
#include "motion_blur_properties.inc"
#include "projected_shadow_properties.inc"
#include "light_effect_properties.inc"
#include "effect_component_properties.inc"

}  // namespace

// Declared in effect_defaults.hpp: a new FX of a kind, as creation adds it.
#include "effect_defaults.inc"

namespace {

void append_unique(std::vector<Uuid>& values, const Uuid& value) {
  if (std::ranges::find(values, value) == values.end()) values.push_back(value);
}

}  // namespace

bool valid_effect_entry(const EffectEntry& value) noexcept {
  if (value.type == EffectType::spectral_refraction && !valid_spectral_refraction(value.spectral_refraction)) return false;
  if (!valid_auto_gain(value.auto_gain) ||
      (value.type == EffectType::auto_gain && !valid_curve(value.auto_gain.remap)) ||
      (value.type == EffectType::swirl && !valid_curve(value.swirl.remap)) ||
      (value.type == EffectType::distance && !valid_curve(value.distance.falloff))) return false;
  if (!valid_light_wrap(value.light_wrap) || (value.type == EffectType::light_wrap && (!valid_curve(value.light_wrap.falloff) ||
      (value.light_wrap_source && !is_uuid_v7(value.light_wrap_source->text())) || (value.light_wrap_point && !is_uuid_v7(value.light_wrap_point->text()))))) return false;
  if (!valid_tone(value.tone) || (value.tone_matte_source && !is_uuid_v7(value.tone_matte_source->text())) || (value.tone_light_point && !is_uuid_v7(value.tone_light_point->text()))) return false;
  if (!valid_refine_matte(value.refine_matte) || (value.refine_matte_keep && !is_uuid_v7(value.refine_matte_keep->text())) || (value.refine_matte_remove && !is_uuid_v7(value.refine_matte_remove->text()))) return false;
  if (!valid_speed_lines(value.speed_lines) || (value.speed_lines_center && !is_uuid_v7(value.speed_lines_center->text())) ||
      (value.speed_lines_path && !is_uuid_v7(value.speed_lines_path->text()))) return false;
  if (!valid_lens_flare(value.lens_flare) || (value.lens_flare_light && !is_uuid_v7(value.lens_flare_light->text())) ||
      (value.lens_flare_dirt_image && !is_uuid_v7(value.lens_flare_dirt_image->text())) ||
      !valid_lens_flare_occluders(value.lens_flare_occluders)) return false;
  if (value.type == EffectType::hsv_curves && !valid_hsv_curves(value.hsv)) return false;
  if (blend_color_space_name(value.ramp_interpolation).empty()) return false;
  if (value.ramp_sampling && ((!uses_effect_color_ramp(value.type) && value.type != EffectType::contour_lines) ||
      !valid_effect_ramp_sampling(*value.ramp_sampling))) return false;
  if (!valid_lens_blur(value.lens) || (value.lens_source && !is_uuid_v7(value.lens_source->text()))) return false;
  if (value.type == EffectType::lens_blur && value.blur_radius > 10000.) return false;
  if (!valid_mask(value.mask) || (value.mask_source && !is_uuid_v7(value.mask_source->text())) ||
      (value.mask_target && !is_uuid_v7(value.mask_target->text()))) return false;
  if (uses_effect_color_ramp(value.type) && (!valid_scalar_noise_settings(value.noise_texture.noise) ||
      !valid_noise_texture_stops(value.noise_texture.stops))) return false;
  if (!valid_gradient_map(value.gradient_map)) return false;
  if (!valid_shadows_highlights(value.shadows_highlights)) return false;
  if (!valid_color_replace(value.color_replace) || !valid_temperature_tint(value.temperature_tint)) return false;
  if (!valid_delta_keyer(value.delta_keyer)) return false;
  for (const auto& source : {value.keyer_clean_plate,value.keyer_solid_source,value.keyer_garbage_source})
    if (source && !is_uuid_v7(source->text())) return false;
  if (!valid_color(value.unmultiply_color) || !valid_color(value.overlay_color)) return false;
  if (!valid_slice(value.slice) || (value.slice_source && !is_uuid_v7(value.slice_source->text()))) return false;
  if (!valid_kaleidoscope(value.kaleidoscope)) return false;
  if (!valid_recursive_repeat(value.recursive_repeat)) return false;
  if (!valid_coordinate_space(value.coordinate_space) ||
      (value.coordinate_space_source && !is_uuid_v7(value.coordinate_space_source->text()))) return false;
  if (!valid_temporal_shift(value.temporal_shift)) return false;
  if (!valid_datamosh(value.datamosh) || !valid_ink_bleed(value.ink_bleed)) return false;
  if (!valid_rain_drops(value.rain_drops)) return false;
  if (!valid_organic_flow(value.organic_flow) || (value.type==EffectType::organic_flow && !valid_curve(value.organic_flow.source_remap))) return false;
  if (!valid_raster_transform(value.transform) || !valid_merge(value.merge)) return false;
  if (!valid_object_image(value.object_image) || (value.object_image_source && !is_uuid_v7(value.object_image_source->text())))
    return false;
  if (!valid_combine_channels(value.combine_channels)) return false;
  if (!valid_corner_pin(value.corner_pin)) return false;
  if (!valid_lens_distortion(value.lens_distortion)) return false;
  if (!valid_swirl(value.swirl)) return false;
  if (!valid_reaction_diffusion(value.reaction_diffusion)) return false;
  if (!valid_lenia(value.lenia)) return false;
  if (!valid_morphology(value.morphology) ||
      (!value.morphology.profile.empty() && !valid_curve(value.morphology.profile))) return false;
  if (!valid_ambient_occlusion_fx(value.ambient_occlusion)) return false;
  if (!valid_flood_fill(value.flood_fill)) return false;
  if (!valid_display(value.display) || !valid_crosshatch(value.crosshatch) || !valid_kuwahara(value.kuwahara) || !valid_sharpen(value.sharpen) || !valid_round_corners(value.round_corners) || !valid_distance(value.distance) || !valid_curvature_fx(value.curvature) || !valid_stroke_fx(value.stroke) || !valid_flow_blur(value.flow_blur) || !valid_compression_cleanup(value.compression_cleanup) || !valid_ink_lines(value.ink_lines) || !valid_deflicker(value.deflicker) || !valid_nan_cleanup(value.nan_cleanup)) return false;
  if (!valid_video_denoise(value.video_denoise) || !valid_seamless_blend(value.seamless_blend) || !valid_fx_baker(value.fx_baker)) return false;
  if (!valid_sdf_blend(value.sdf_blend) || !valid_vignette(value.vignette) || (value.vignette_source && !is_uuid_v7(value.vignette_source->text()))) return false;
  if (!valid_color_simplify(value.color_simplify) || !valid_remove_small_details(value.remove_small_details)) return false;
  if (!valid_edge_smoothing(value.edge_smoothing) || !valid_mosaic(value.mosaic)) return false;
  if (!valid_halftone_fx(value.halftone) || !valid_halftone_shape_list(value.halftone_shapes)) return false;
  if (!valid_light_effect(value) || !valid_channel_shuffle(value.channel_shuffle) || !valid_posterize(value.posterize) || !valid_threshold(value.threshold)) return false;
  if (!valid_fragment_shift(value.fragment_shift)) return false;
  if (!valid_invert_colors(value.invert_colors) || !valid_ocio_effect(value.ocio)) return false;
  if (!valid_databend(value.databend)) return false;
  if (!valid_pixel_sort(value.pixel_sort)) return false;
  if (!valid_normal_map(value.normal_map)) return false;
  if (!valid_focus_blur(value.focus_blur) ||
      (value.focus_blur_source && !is_uuid_v7(value.focus_blur_source->text()))) return false;
  if (!valid_slope_blur(value.slope_blur) || !valid_texture_blend(value.texture_blend)) return false;
  if (!valid_st_map(value.st_map) || !valid_surface_map(value.surface_map) || (value.type == EffectType::surface_map &&
      (!valid_curve(value.surface_map.response) ||
       (value.surface_source && !is_uuid_v7(value.surface_source->text())) ||
       (value.surface_reflection_source && !is_uuid_v7(value.surface_reflection_source->text()))))) return false;
  if (!valid_contour(value.contour) || (value.type==EffectType::contour_lines &&
      (!valid_curve(value.contour.remap) || !valid_noise_texture_stops(value.contour.stops)))) return false;
  if (!valid_bevel(value.bevel) || (value.type == EffectType::bevel_emboss &&
      !std::ranges::all_of(value.bevel_profiles, [](const auto& p) { return valid_curve(p); }))) return false;
  if (!std::isfinite(value.opacity) || value.opacity < 0 || value.opacity > 1 ||
      !valid_field_layers(value.fields)) return false;
  if (!valid_projected_shadow(value) || !valid_neighborhood(value.neighborhood)) return false;
  if (!valid_dither(value.dither) || !valid_palette(value.palette)) return false;
  if (!valid_transition(value.transition) || !valid_scalar_noise_settings(value.transition_noise) ||
      (value.transition_shape_source && !is_uuid_v7(value.transition_shape_source->text())) ||
      (value.transition_luma_source && !is_uuid_v7(value.transition_luma_source->text()))) return false;
  if (effect_group_input_name(value.group_input).empty() || effect_group_composition_name(value.group_composition).empty() ||
      !std::isfinite(value.group_opacity) || value.group_opacity < 0.0 ||
      value.group_opacity > 1.0 || !valid_repeat_intent(value.repeat) || (value.group &&
      !is_uuid_v7(value.group->text()))) return false;
  if (!valid_color(value.shadow_color) || !valid_echo(value) || !valid_motion_blur(value)) return false;
  if (!is_uuid_v7(value.id.text()) || value.type_discriminator.empty() ||
      value.version == 0) return false;
  if (value.type == EffectType::unknown)
    return !value.enabled && parse_effect_type(value.type_discriminator) == EffectType::unknown;
  if (value.type_discriminator != effect_type_name(value.type) ||
      !value.opaque_payload.empty() || !is_finite(value.blur_radius) ||
      value.blur_radius < 0.0 || !is_finite(value.directional_distance) ||
      blend_color_space_name(value.blur_color_space).empty() ||
      value.directional_distance < 0.0 || !is_finite(value.directional_angle) ||
      value.directional_angle < -180.0 || value.directional_angle > 180.0 ||
      static_cast<unsigned>(value.radial_blur_mode) >
          static_cast<unsigned>(RadialBlurMode::zoom) ||
      !is_finite(value.radial_blur_distance) || value.radial_blur_distance < 0.0 ||
      !is_finite(value.radial_blur_center_x) || std::abs(value.radial_blur_center_x) > 1.0e6 ||
      !is_finite(value.radial_blur_center_y) || std::abs(value.radial_blur_center_y) > 1.0e6 ||
      (value.path_blur_source && !is_uuid_v7(value.path_blur_source->text())) ||
      !is_finite(value.path_blur_distance) || value.path_blur_distance < 0.0 ||
      !is_finite(value.path_blur_radius) || value.path_blur_radius < 0.0 ||
      !is_finite(value.path_blur_strength) || value.path_blur_strength < 0.0 ||
      value.path_blur_strength > 1.0 ||
      !is_finite(value.film_grain_amount) || value.film_grain_amount < 0.0 ||
      value.film_grain_amount > 1.0 || !is_finite(value.film_grain_size) ||
      value.film_grain_size < 0.25 || value.film_grain_size > 32.0 ||
      !is_finite(value.film_grain_roughness) || value.film_grain_roughness < 0.0 ||
      value.film_grain_roughness > 1.0 || !is_finite(value.film_grain_softness) ||
      value.film_grain_softness < 0.0 || value.film_grain_softness > 1.0 ||
      !is_finite(value.film_grain_color_amount) || value.film_grain_color_amount < 0.0 ||
      value.film_grain_color_amount > 1.0 || !is_finite(value.film_grain_shadows) ||
      value.film_grain_shadows < 0.0 || value.film_grain_shadows > 1.0 ||
      !is_finite(value.film_grain_midtones) || value.film_grain_midtones < 0.0 ||
      value.film_grain_midtones > 1.0 || !is_finite(value.film_grain_highlights) ||
      value.film_grain_highlights < 0.0 || value.film_grain_highlights > 1.0 ||
      value.film_grain_seed < 0 || !is_finite(value.film_grain_evolution) ||
      value.film_grain_evolution < 0.0 || value.film_grain_evolution > 1000.0 ||
      static_cast<unsigned>(value.film_grain_mapping) >
          static_cast<unsigned>(FilmGrainMapping::canvas) ||
      !is_finite(value.noise_deform_amount.x) ||
      !is_finite(value.noise_deform_amount.y) ||
      std::abs(value.noise_deform_amount.x) > 1.0e6 ||
      std::abs(value.noise_deform_amount.y) > 1.0e6 ||
      !valid_scalar_noise_settings(value.noise_deform_noise) ||
      !is_finite(value.pixelate_size) || value.pixelate_size < 1.0 ||
      value.pixelate_size > 1000.0 || value.switch_index > kMaximumFxSwitchIndex ||
      !valid_chromatic_aberration(value) ||
      !is_finite(value.spread_radius) || value.spread_radius < 0.0 ||
      !is_finite(value.shadow_offset.x) ||
      !is_finite(value.shadow_offset.y) || !is_finite(value.shadow_opacity) ||
      value.shadow_opacity < 0.0 || value.shadow_opacity > 1.0 ||
      !is_public_blend_mode(value.blend_mode) ||
      effect_wrap_edges_name(value.wrap_edges).empty() ||
      !is_finite(value.adjustment_mix) || value.adjustment_mix < 0.0 ||
      value.adjustment_mix > 1.0 || !is_finite(value.hue_shift) ||
      value.hue_shift < -180.0 || value.hue_shift > 180.0 ||
      !is_finite(value.saturation) || value.saturation < -1.0 ||
      value.saturation > 1.0 || !is_finite(value.luminance) ||
      value.luminance < -1.0 || value.luminance > 1.0 ||
      !is_finite(value.colorize_hue) || value.colorize_hue < 0.0 ||
      value.colorize_hue > 360.0 || !is_finite(value.colorize_saturation) ||
      value.colorize_saturation < 0.0 || value.colorize_saturation > 1.0 ||
      !is_finite(value.brightness) || value.brightness < -1.0 ||
      value.brightness > 1.0 || !is_finite(value.contrast) ||
      value.contrast < -1.0 || value.contrast > 1.0 ||
      !is_finite(value.gamma) || value.gamma < 0.01 || value.gamma > 10.0 ||
      !valid_levels(value.levels)) return false;
  if (value.type == EffectType::curves)
    return std::ranges::all_of(value.curves.channels, valid_curve);
  return true;
}

const std::vector<EffectEntry>* EffectFamily::effect_entries(
    const Uuid& style_or_definition) const noexcept {
  const auto* definition = resolve_definition(doc(), style_or_definition);
  return definition ? &definition->effects : nullptr;
}

const std::vector<EffectEntry>* EffectFamily::effect_entries(const Uuid& owner, const Uuid& effect) const noexcept {
  if (const auto* effects = effect_entries(owner)) return effects;
  return graph_effect_tag(doc(), owner, effect) ? effect_list_of(doc(), owner, effect) : nullptr;
}


#include "effect_creation.inc"
#include "vecto/core/property_graph_node_kind.hpp"

std::vector<Uuid> EffectFamily::add_effects(
    const std::vector<Uuid>& targets, EffectType type) {
  if (targets.empty() || type == EffectType::unknown) return {};
  Document candidate = doc();
  std::vector<Uuid> result;
  std::unordered_set<std::string> unique;
  for (const auto& target : targets) {
    if (!unique.insert(target.text()).second) continue;
    const auto effect = candidate.effects.add_effect(target, type);
    if (effect.text().empty()) return {};
    result.push_back(effect);
  }
  if (result.empty() || !candidate.finite()) return {};
  doc() = std::move(candidate);
  return result;
}

Uuid EffectFamily::duplicate_effect(const Uuid& target, const Uuid& effect_id,
                                    std::size_t index) {
  return copy_effect(target, effect_id, target, index);
}

Uuid EffectFamily::copy_effect(const Uuid& source, const Uuid& effect_id, const Uuid& target,
                               std::size_t index, const Document* from) {
  const Document& reading = from ? *from : doc();
  const auto* origin = resolve_definition(reading, source);
  auto* definition = resolve_definition(doc(), target);
  if (!origin || !definition || !owners_editable(doc(), definition->id)) return {};
  // A snapshot's stack is never this document's, even when the ids match.
  const bool same = !from && origin == definition;
  const auto found = std::ranges::find(origin->effects, effect_id, &EffectEntry::id);
  if (found == origin->effects.end()) return {};
  EffectEntry copy = *found;
  std::vector<Uuid> children;
  if (effect_container(copy.type) || copy.type == EffectType::fx_graph)
    for (const auto& child : origin->effects) if (child.group == effect_id) children.push_back(child.id);
  copy.id = make_uuid_v7();
  if (!same) copy.group.reset();  // The caller places cross-stack copies.
  std::unordered_map<std::string, Uuid> copied_ids{{effect_id.text(),copy.id}};
  for (auto& layer : copy.fields) {
    const auto id = make_uuid_v7(); copied_ids.emplace(layer.id.text(), id); layer.id = id;
    for (auto& point : layer.remap) {
      const auto next = make_uuid_v7(); copied_ids.emplace(point.id.text(), next); point.id = next;
    }
  }
  for (auto& layer : copy.fields) if (layer.parent_id) layer.parent_id = copied_ids.at(layer.parent_id->text());
  for (auto& channel : copy.curves.channels)
    for (auto& point : channel) {
      const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id;
    }
  for (auto& channel : copy.hsv.curves)
    for (auto& point : channel) {
      const auto id = make_uuid_v7(); copied_ids.emplace(point.id.text(), id); point.id = id;
    }
  for (auto* profile : {&copy.noise_deform_noise.remap, &copy.organic_flow.noise.remap, &copy.organic_flow.source_remap}) for (auto& point : *profile) {
    const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id;
  }
  for (auto& point : copy.noise_texture.noise.remap) {
    const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id;
  }
  for (auto& stop : copy.noise_texture.stops) {
    const auto id=make_uuid_v7(); copied_ids.emplace(stop.id.text(),id); stop.id=id;
  }
  for (auto& stop : copy.contour.stops) {
    const auto id=make_uuid_v7(); copied_ids.emplace(stop.id.text(),id); stop.id=id;
  }
  for (auto& point : copy.contour.remap) {
    const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id;
  }
  for (auto& point : copy.auto_gain.remap) {
    const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id;
  }
  for (auto& point : copy.swirl.remap) {
    const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id;
  }
  for (auto& point : copy.light_wrap.falloff) { const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id; }
  for (auto& point : copy.distance.falloff) { const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id; }
  for (auto& point : copy.morphology.profile) { const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id; }
  for (auto& point : copy.surface_map.response) {
    const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id;
  }
  renew_lens_flare_ids(copy, [&](Uuid& value) {
    const auto id = make_uuid_v7(); copied_ids.emplace(value.text(), id); value = id;
  });
  if (copy.type == EffectType::spectral_refraction) for (auto& light : copy.spectral_refraction.lights) {
    const auto id = make_uuid_v7(); copied_ids.emplace(light.id.text(), id); light.id = id;
  }
  for (auto* profiles : {&copy.echo_profiles, &copy.bevel_profiles})
    for (auto& profile : *profiles)
      for (auto& point : profile) {
        const auto id=make_uuid_v7(); copied_ids.emplace(point.id.text(),id); point.id=id;
      }
  for (auto& point : copy.transition_noise.remap) {
    const auto id = make_uuid_v7();
    copied_ids.emplace(point.id.text(), id);
    point.id = id;
  }
  doc().clone_appearance_animation(origin->id,definition->id,copied_ids,false,!same,from);
  auto* effects = &definition->effects;
  const auto after = same ? static_cast<std::size_t>(found - effects->begin()) + 1 : effects->size();
  effects->insert(effects->begin() + static_cast<std::ptrdiff_t>(
      insertion_index(index == append_index ? after : index, effects->size())), copy);
  doc().mark_changed(doc().appearance.style_owners(definition->id), false);
  std::unordered_map<std::string, Uuid> cloned_children;
  for (const auto& child : children) {
    const auto cloned = copy_effect(source, child, target, append_index, from);
    cloned_children.emplace(child.text(), cloned);
    auto& entries = resolve_definition(doc(), target)->effects;
    const auto value = std::ranges::find(entries, cloned, &EffectEntry::id);
    if (value != entries.end()) value->group = copy.id;
  }
  // A copied FX Graph's member nodes name the copied members.
  if (copy.type == EffectType::fx_graph) {
    auto& entries = resolve_definition(doc(), target)->effects;
    const auto value = std::ranges::find(entries, copy.id, &EffectEntry::id);
    if (value != entries.end()) remap_fx_graph(value->graph.write(), copy.id, [&](const Uuid& id) -> const Uuid* {
      const auto found = cloned_children.find(id.text());
      return found == cloned_children.end() ? nullptr : &found->second;
    });
  }
#include "mask_duplicate_targets.inc"
  if (!same) for (auto& effect : definition->effects)  // Targets outside this stack were not copied.
    if (effect.mask_target && std::ranges::find(definition->effects, *effect.mask_target, &EffectEntry::id) ==
        definition->effects.end()) effect.mask_target.reset();
  return copy.id;
}

std::vector<Uuid> EffectFamily::transfer_effects(const Uuid& source, const std::vector<Uuid>& effects,
                                                 const Uuid& target) {
  auto* origin = resolve_definition(doc(), source);
  auto* destination = resolve_definition(doc(), target);
  if (!origin || !destination || origin == destination || effects.empty() ||
      !owners_editable(doc(), origin->id) || !owners_editable(doc(), destination->id)) return {};
  const auto destination_owners = doc().appearance.style_owners(destination->id);
  const bool mask_owner = std::ranges::any_of(destination_owners, [&](const Uuid& owner) {
    return doc().masks.find(owner) != nullptr;
  });
  if (std::ranges::any_of(destination_owners, [&](const Uuid& owner) {
        return !object_capabilities(doc(), owner).image_effects;
      })) return {};

  const auto& entries = origin->effects;
  std::unordered_set<std::string> moving;
  const auto add_branch = [&](const Uuid& root) {
    moving.insert(root.text());
    for (const auto& entry : entries)
      if (effect_descends_from(entries, entry.id, root)) moving.insert(entry.id.text());
  };
  for (const auto& effect : effects) {
    if (std::ranges::find(entries, effect, &EffectEntry::id) == entries.end()) return {};
    add_branch(effect);
  }
  // A mask is bound to its stage by identity, so it follows the stage.
  for (bool grew = true; grew;) {
    grew = false;
    for (const auto& entry : entries) {
      if (entry.type != EffectType::mask || !entry.mask_target || moving.contains(entry.id.text()) ||
          !moving.contains(entry.mask_target->text())) continue;
      add_branch(entry.id);
      grew = true;
    }
  }

  std::vector<EffectEntry> moved;
  std::vector<Uuid> roots;
  for (const auto& entry : entries) {
    if (!moving.contains(entry.id.text())) continue;
    if (mask_owner && !mask_processing_effect(entry.type)) return {};
    auto& value = moved.emplace_back(entry);
    if (!value.group || !moving.contains(value.group->text())) {
      value.group.reset();
      roots.push_back(value.id);
    }
    // A stage left behind cannot be reached from the new stack.
    if (value.mask_target && !moving.contains(value.mask_target->text())) value.mask_target.reset();
  }
  const auto origin_id = origin->id;
  const auto destination_id = destination->id;
  std::erase_if(origin->effects, [&](const EffectEntry& entry) { return moving.contains(entry.id.text()); });
  destination->effects.insert(destination->effects.end(), std::make_move_iterator(moved.begin()),
                              std::make_move_iterator(moved.end()));

  // Tracks live on the definition and address the effect by ID ("effect.<id>.<field>").
  constexpr std::string_view prefix = "effect.";
  const auto moves_with_effect = [&](const AnimationTrack& track) {
    if (track.owner != origin_id || !track.property.starts_with(prefix)) return false;
    const auto end = track.property.find('.', prefix.size());
    return moving.contains(track.property.substr(prefix.size(), end - prefix.size()));
  };
  if (std::ranges::any_of(doc().base_animation_tracks(), moves_with_effect))
    for (auto& track : doc().mutable_animation_tracks())
      if (moves_with_effect(track)) track.owner = destination_id;

  doc().mark_changed(doc().appearance.style_owners(origin_id), false);
  doc().mark_changed(doc().appearance.style_owners(destination_id), false);
  return roots;
}

Uuid EffectFamily::add_fx_style(const Uuid& owner) {
  if (!object_capabilities(doc(), owner).image_effects ||
      doc().effective_lock(owner, LockScope::hierarchy)) return {};
  if (!doc().appearance.appearance_of(owner)) doc().append(doc().appearances_, {owner, {}, {}});
  auto* appearance = doc().appearance.mutable_appearance_of(owner);
  if (!appearance) return {};
  StyleDefinitionIntent definition;
  definition.id = make_uuid_v7();
  const auto id = definition.id;
  StyleTagIntent tag{make_uuid_v7(), owner, id, true};
  doc().style_definitions_.push_back(std::move(definition));
  doc().style_tags_.push_back(tag);
  appearance->style_tags.push_back(tag.id);
  doc().mark_changed({owner}, false);
  return id;
}

bool EffectFamily::delete_effect(const Uuid& target, const Uuid& effect_id) noexcept {
  auto* definition = resolve_definition(doc(), target);
  if (!definition || !owners_editable(doc(), definition->id)) return false;
  auto* effects = &definition->effects;
  const auto old_size = effects->size();
  std::vector<Uuid> removed;
  for (const auto& effect : *effects)
    if (effect.id == effect_id || effect_descends_from(*effects, effect.id, effect_id)) removed.push_back(effect.id);
  std::erase_if(*effects, [&](const EffectEntry& effect) {
    return std::ranges::find(removed, effect.id) != removed.end();
  });
  if (effects->size() == old_size) return false;
  // A deleted FX Graph member takes its node and that node's wires with it.
  for (auto& effect : *effects) if (effect.type == EffectType::fx_graph) {
    const auto& nodes = effect.graph->nodes;
    if (std::ranges::none_of(nodes, [&](const auto& node) { return std::ranges::find(removed, node.id) != removed.end(); }))
      continue;
    auto& graph = effect.graph.write();
    std::erase_if(graph.nodes, [&](const auto& node) { return std::ranges::find(removed, node.id) != removed.end(); });
    for (auto& node : graph.nodes)
      for (auto& input : node.inputs)
        if (input && std::ranges::find(removed, *input) != removed.end()) input.reset();
  }
  doc().mark_changed(doc().appearance.style_owners(definition->id), false);
  return true;
}

bool EffectFamily::move_effect(const Uuid& target, const Uuid& effect_id,
                               std::size_t index) noexcept {
  auto* definition = resolve_definition(doc(), target);
  if (!definition || !owners_editable(doc(), definition->id)) return false;
  auto* effects = &definition->effects;
  if (index >= effects->size()) return false;
  const auto found = std::ranges::find(*effects, effect_id, &EffectEntry::id);
  if (found == effects->end()) return false;
  // FX Graph members have no stack position; their node places them.
  if (fx_graph_container_of(*effects, *found)) return false;
  const auto old = static_cast<std::size_t>(found - effects->begin());
  if (old == index) return false;
  auto moved = std::move(*found);
  effects->erase(found);
  effects->insert(effects->begin() + static_cast<std::ptrdiff_t>(index), std::move(moved));
  doc().mark_changed(doc().appearance.style_owners(definition->id), false);
  return true;
}

#include "fx_group_operations.inc"

bool EffectFamily::set_effect_enabled(const Uuid& target, const Uuid& effect_id,
                                      bool enabled) noexcept {
  auto* definition = resolve_definition(doc(), target);
  if (!definition || !owners_editable(doc(), definition->id)) return false;
  auto* effects = &definition->effects;
  const auto found = std::ranges::find(*effects, effect_id, &EffectEntry::id);
  if (found == effects->end() || found->type == EffectType::unknown ||
      found->enabled == enabled) return false;
  found->enabled = enabled;
  doc().mark_changed(doc().appearance.style_owners(definition->id), false);
  return true;
}

bool EffectFamily::set_effect_properties(
    const std::vector<EffectSelection>& selections,
    const EffectProperties& properties) noexcept {
  const bool has_value = properties.opacity || properties.fields || properties.dither || properties.palette || properties.neighborhood || has_projected_edit(properties) || properties.group || properties.group_name || properties.group_input || properties.group_composition || properties.group_opacity || properties.repeat || properties.effect_only || has_motion_blur_edit(properties) || has_echo_edit(properties) || properties.enabled || properties.blur_radius ||
      properties.blur_color_space || properties.blur_protect_alpha || properties.directional_distance || properties.directional_angle ||
      properties.radial_blur_mode || properties.radial_blur_sharp || properties.radial_blur_distance ||
      properties.radial_blur_center_x || properties.radial_blur_center_y ||
      properties.path_blur_source || properties.path_blur_distance ||
      properties.path_blur_radius || properties.path_blur_strength ||
      properties.film_grain_amount || properties.film_grain_size ||
      properties.film_grain_roughness || properties.film_grain_softness ||
      properties.film_grain_monochromatic || properties.film_grain_color_amount ||
      properties.film_grain_shadows || properties.film_grain_midtones ||
      properties.film_grain_highlights || properties.film_grain_seed ||
      properties.film_grain_evolution || properties.film_grain_mapping ||
      properties.film_grain_seamless ||
      properties.noise_deform_amount ||
      properties.noise_deform_noise || properties.pixelate_size || properties.switch_index || has_chromatic_edit(properties) ||
      properties.spread_radius ||
      properties.shadow_offset || properties.shadow_color ||
      properties.shadow_opacity || properties.blend_mode || properties.wrap_edges || properties.adjustment_mix ||
      properties.hue_shift || properties.saturation || properties.luminance ||
      properties.colorize || properties.colorize_hue || properties.colorize_saturation ||
      properties.brightness || properties.contrast || properties.gamma ||
      properties.linear_light || properties.levels || properties.curves || properties.has_components();
  if (selections.empty() || !has_value) return false;
  if (properties.group_composition && effect_group_composition_name(*properties.group_composition).empty()) return false;
  if (properties.group_input && effect_group_input_name(*properties.group_input).empty()) return false;
  if (properties.group_opacity && (!std::isfinite(*properties.group_opacity) ||
      *properties.group_opacity < 0.0 || *properties.group_opacity > 1.0)) return false;

  EffectEntry probe;
  probe.id = selections.front().effect;
  if (properties.opacity) probe.opacity = *properties.opacity;
  if (properties.fields) {
    probe.fields = *properties.fields;
    // A graph FX node's source layers name the nodes wired into its Field sockets.
    const auto& first = selections.front();
    const auto* graph = graph_effect_tag(doc(), first.definition, first.effect);
    if (graph ? !graph_field_layers_valid(*graph, first.effect, probe.fields)
              : std::ranges::any_of(probe.fields, [&](const FieldAssignment& layer) {
                  return layer.kind == FieldLayerKind::source && !doc().find_field(layer.field_id);
                })) return false;
  }
#define MOTION_BLUR_FIELD(M) if (properties.M) probe.M = *properties.M;
#include "vecto/core/motion_blur_fields.inc"
#undef MOTION_BLUR_FIELD
#define ECHO_FIELD(M) if (properties.M) probe.M = *properties.M;
#include "vecto/core/echo_fields.inc"
#undef ECHO_FIELD
  if (properties.blur_radius) probe.blur_radius = *properties.blur_radius;
  if (properties.blur_color_space) probe.blur_color_space = *properties.blur_color_space;
  if (properties.blur_protect_alpha) probe.blur_protect_alpha = *properties.blur_protect_alpha;
  if (properties.directional_distance)
    probe.directional_distance = *properties.directional_distance;
  if (properties.directional_angle)
    probe.directional_angle = *properties.directional_angle;
  if (properties.radial_blur_mode)
    probe.radial_blur_mode = *properties.radial_blur_mode;
  if (properties.radial_blur_distance)
    probe.radial_blur_distance = *properties.radial_blur_distance;
  if (properties.radial_blur_center_x) probe.radial_blur_center_x = *properties.radial_blur_center_x;
  if (properties.radial_blur_sharp) probe.radial_blur_sharp = *properties.radial_blur_sharp;
  if (properties.radial_blur_center_y) probe.radial_blur_center_y = *properties.radial_blur_center_y;
  if (properties.path_blur_source)
    probe.path_blur_source = *properties.path_blur_source;
  if (properties.path_blur_distance)
    probe.path_blur_distance = *properties.path_blur_distance;
  if (properties.path_blur_radius)
    probe.path_blur_radius = *properties.path_blur_radius;
  if (properties.path_blur_strength)
    probe.path_blur_strength = *properties.path_blur_strength;
  if (properties.film_grain_amount)
    probe.film_grain_amount = *properties.film_grain_amount;
  if (properties.film_grain_size) probe.film_grain_size = *properties.film_grain_size;
  if (properties.film_grain_roughness)
    probe.film_grain_roughness = *properties.film_grain_roughness;
  if (properties.film_grain_softness)
    probe.film_grain_softness = *properties.film_grain_softness;
  if (properties.film_grain_color_amount)
    probe.film_grain_color_amount = *properties.film_grain_color_amount;
  if (properties.film_grain_shadows)
    probe.film_grain_shadows = *properties.film_grain_shadows;
  if (properties.film_grain_midtones)
    probe.film_grain_midtones = *properties.film_grain_midtones;
  if (properties.film_grain_highlights)
    probe.film_grain_highlights = *properties.film_grain_highlights;
  if (properties.film_grain_seed) probe.film_grain_seed = *properties.film_grain_seed;
  if (properties.film_grain_evolution)
    probe.film_grain_evolution = *properties.film_grain_evolution;
  if (properties.film_grain_mapping)
    probe.film_grain_mapping = *properties.film_grain_mapping;
  if (properties.film_grain_seamless)
    probe.film_grain_seamless = *properties.film_grain_seamless;
  if (properties.noise_deform_amount)
    probe.noise_deform_amount = *properties.noise_deform_amount;
  if (properties.noise_deform_noise)
    probe.noise_deform_noise = *properties.noise_deform_noise;
  if (properties.pixelate_size) probe.pixelate_size = *properties.pixelate_size;
  if (properties.switch_index) probe.switch_index = *properties.switch_index;
  apply_chromatic_edit(probe, properties);
  if (properties.spread_radius) probe.spread_radius = *properties.spread_radius;
  if (properties.shadow_offset) probe.shadow_offset = *properties.shadow_offset;
  if (properties.shadow_opacity) probe.shadow_opacity = *properties.shadow_opacity;
  if (properties.blend_mode) probe.blend_mode = *properties.blend_mode;
  if (properties.adjustment_mix) probe.adjustment_mix = *properties.adjustment_mix;
  if (properties.hue_shift) probe.hue_shift = *properties.hue_shift;
  if (properties.saturation) probe.saturation = *properties.saturation;
  if (properties.luminance) probe.luminance = *properties.luminance;
  if (properties.colorize_hue) probe.colorize_hue = *properties.colorize_hue;
  if (properties.colorize_saturation)
    probe.colorize_saturation = *properties.colorize_saturation;
  if (properties.brightness) probe.brightness = *properties.brightness;
  if (properties.contrast) probe.contrast = *properties.contrast;
  if (properties.gamma) probe.gamma = *properties.gamma;
  if (properties.levels) probe.levels = *properties.levels;
  if (properties.curves) {
    probe.type = EffectType::curves;
    probe.type_discriminator = "curves";
    probe.curves = *properties.curves;
  }
  apply_projected_edit(probe, properties);
  if (properties.neighborhood) apply_neighborhood_patch(probe.neighborhood, *properties.neighborhood);
  if (properties.dither) apply_dither_patch(probe.dither, *properties.dither);
  if (properties.palette) apply_palette_patch(probe.palette, *properties.palette);
  if (!valid_effect_entry(probe)) return false;

  const bool spatial = properties.blur_radius || properties.spread_radius;
  const bool directional = properties.directional_distance ||
      properties.directional_angle;
  const bool radial = properties.radial_blur_mode || properties.radial_blur_sharp ||
      properties.radial_blur_distance || properties.radial_blur_center_x || properties.radial_blur_center_y;
  const bool path_blur = properties.path_blur_source ||
      properties.path_blur_distance || properties.path_blur_radius ||
      properties.path_blur_strength;
  const bool film_grain = properties.film_grain_amount ||
      properties.film_grain_size || properties.film_grain_roughness ||
      properties.film_grain_softness || properties.film_grain_monochromatic ||
      properties.film_grain_color_amount || properties.film_grain_shadows ||
      properties.film_grain_midtones || properties.film_grain_highlights ||
      properties.film_grain_seed || properties.film_grain_evolution ||
      properties.film_grain_mapping || properties.film_grain_seamless;
  const bool noise_deform = properties.noise_deform_amount ||
      properties.noise_deform_noise;
  const bool pixelate = properties.pixelate_size.has_value();
  const bool fx_switch = properties.switch_index.has_value();
  const bool chromatic = has_chromatic_edit(properties);
  const bool light = properties.shadow_offset || properties.shadow_color ||
      properties.shadow_opacity;
  const bool hsl = properties.hue_shift || properties.saturation ||
      properties.luminance || properties.colorize || properties.colorize_hue ||
      properties.colorize_saturation;
  const bool bcg = properties.brightness || properties.contrast ||
      properties.gamma || properties.linear_light;
  const bool adjustment = properties.adjustment_mix.has_value();

  struct Located final { Uuid definition; EffectEntry* effect; };
  std::vector<Located> located;
  std::unordered_set<std::string> unique;
  for (const auto& selection : selections) {
    // A Style definition's FX, or an FX node of one of an object's graphs.
    auto* effects = mutable_effect_list_of(doc(), selection.definition, selection.effect);
    if (!effects || !owners_editable(doc(), selection.definition)) return false;
    const auto found = std::ranges::find(*effects, selection.effect, &EffectEntry::id);
    if (found == effects->end() || found->type == EffectType::unknown) return false;
    if (properties.repeat && found->type != EffectType::group && found->type != EffectType::fx_repeat) return false;
    // FX Graph membership changes only through graph nodes (fx_graph.hpp).
    if (properties.group && (fx_graph_container_of(*effects, *found) || (*properties.group &&
        std::ranges::any_of(*effects, [&](const EffectEntry& entry) {
          return entry.id == **properties.group && entry.type == EffectType::fx_graph;
        })))) return false;
    if ((properties.group_name || properties.group_input || properties.group_composition || properties.group_opacity) &&
        found->type != EffectType::group && found->type != EffectType::fx_graph) return false;
    if (auto next = found->repeat; properties.repeat && (apply_repeat_patch(next, *properties.repeat), !valid_repeat_intent(next))) return false;
    if (properties.effect_only && !is_light_effect(found->type)) return false;
    if (properties.group) {
      if (*properties.group) {
        const auto parent = std::ranges::find(*effects, **properties.group, &EffectEntry::id);
        if (parent == effects->end() || !effect_container(parent->type) || parent->id == found->id ||  // no Step in a Step
            (parent->type == EffectType::step && found->type == EffectType::step) ||
            effect_descends_from(*effects, parent->id, found->id)) return false;
      }
    }
    const bool supports_spatial = found->type == EffectType::high_pass || found->type == EffectType::gaussian_blur || found->type == EffectType::lens_blur ||
        is_light_effect(found->type);
    if ((has_motion_blur_edit(properties) && found->type != EffectType::motion_blur) ||
        (properties.blur_color_space && (effect_category(found->type) != EffectCategory::blur || found->type == EffectType::lens_blur)) ||
        (properties.blur_protect_alpha && effect_category(found->type) != EffectCategory::blur) ||
        !valid_projected_edit_type(found->type,properties) ||
        (properties.spread_radius && (found->type == EffectType::projected_shadow || found->type == EffectType::lens_blur)) ||
        (has_echo_edit(properties) && found->type != EffectType::echo) ||
        (spatial && !supports_spatial) ||
        (directional && found->type != EffectType::directional_blur) ||
        (radial && found->type != EffectType::radial_blur) ||
        (path_blur && found->type != EffectType::path_blur) ||
        (film_grain && found->type != EffectType::film_grain) ||
        (noise_deform && found->type != EffectType::noise_deform) ||
        (pixelate && found->type != EffectType::pixelate) ||
        (fx_switch && found->type != EffectType::fx_switch) ||
        (properties.neighborhood && found->type != EffectType::neighborhood_filter) ||
        (properties.dither && found->type != EffectType::dither) ||
        (properties.palette && found->type != EffectType::color_palette) ||
        (chromatic && found->type != EffectType::chromatic_aberration) ||
        (properties.blend_mode && !is_public_blend_mode(*properties.blend_mode)) ||
        (properties.wrap_edges && (effect_wrap_edges_name(*properties.wrap_edges).empty() ||
                                   !effect_wraps_tile_edges(found->type))) ||
        (light && !is_light_effect(found->type)) ||
        (hsl && found->type != EffectType::hue_saturation_luminance) ||
        (bcg && found->type != EffectType::brightness_contrast_gamma) ||
        (properties.levels && found->type != EffectType::levels) ||
        (properties.curves && found->type != EffectType::curves) ||
        (adjustment && !is_color_effect(found->type) && found->type != EffectType::color_overlay && found->type != EffectType::shadows_highlights)) return false;
    if (properties.path_blur_source && *properties.path_blur_source) {
      const auto& source = **properties.path_blur_source;
      if (!doc().find_path(source) && !doc().find_primitive(source))
        return false;
    }
    if (properties.transition_shape_source && *properties.transition_shape_source) {
      const auto& id = **properties.transition_shape_source;
      if (!doc().find_path(id) && !doc().find_primitive(id)) return false;
    }
    if (properties.slice_source && *properties.slice_source &&
        !valid_path_blur_reference(doc(), optional_reference_value(*properties.slice_source))) return false;
    if (properties.coordinate_space_source && *properties.coordinate_space_source &&
        !valid_path_blur_reference(doc(), optional_reference_value(*properties.coordinate_space_source))) return false;
    if (properties.lens_source && !valid_effect_source_reference(doc(), "lens.source", optional_reference_value(*properties.lens_source))) return false;
    for (const auto& source : {properties.keyer_clean_plate,properties.keyer_solid_source,properties.keyer_garbage_source})
      if (source && !valid_effect_source_reference(doc(),EffectSourceRule::object,optional_reference_value(*source))) return false;
    if (properties.texture_source && !valid_effect_source_reference(doc(),
            found->type == EffectType::stroke ? EffectSourceRule::pattern : EffectSourceRule::object,
            optional_reference_value(*properties.texture_source))) return false;
    if (properties.object_image_source &&
        !valid_effect_source_reference(doc(), "object_image.source", optional_reference_value(*properties.object_image_source)))
      return false;
    if ((properties.fx_reference_source && !valid_effect_source_reference(doc(), "fx_reference.source", optional_reference_value(*properties.fx_reference_source))) || (properties.st_map_source && !valid_effect_source_reference(doc(), "st_map.source_object", optional_reference_value(*properties.st_map_source))) || (properties.focus_blur_source && !valid_effect_source_reference(doc(), "focus_blur.depth_source", optional_reference_value(*properties.focus_blur_source))) || (properties.surface_source && !valid_effect_source_reference(doc(), "surface_map.source_object", optional_reference_value(*properties.surface_source)))) return false;
    if (properties.surface_reflection_source && !valid_effect_source_reference(doc(), "surface_map.reflection_object", optional_reference_value(*properties.surface_reflection_source))) return false;
    if ((properties.light_wrap_source && !valid_effect_source_reference(doc(), "light_wrap.source_object", optional_reference_value(*properties.light_wrap_source))) || (properties.light_wrap_point && !valid_effect_source_reference(doc(), "light_wrap.point_object", optional_reference_value(*properties.light_wrap_point)))) return false;
    if (properties.vignette_source && *properties.vignette_source && !valid_path_blur_reference(doc(), optional_reference_value(*properties.vignette_source))) return false;
    if ((properties.speed_lines_center && !valid_effect_source_reference(doc(), "speed_lines.center_object", optional_reference_value(*properties.speed_lines_center))) ||
        (properties.speed_lines_path && *properties.speed_lines_path && !valid_path_blur_reference(doc(), optional_reference_value(*properties.speed_lines_path)))) return false;
    if (properties.halftone_shapes) {
      if (!valid_halftone_shape_list(*properties.halftone_shapes)) return false;
      for (const auto& shape : *properties.halftone_shapes)
        if (!is_curve_reference_source(doc(), shape)) return false;
    }
    if (properties.lens_flare_light && !valid_effect_source_reference(doc(), "lens_flare.light_object", optional_reference_value(*properties.lens_flare_light))) return false;
    if (properties.lens_flare_dirt_image &&
        !valid_effect_source_reference(doc(), "lens_flare.dirt_image", optional_reference_value(*properties.lens_flare_dirt_image)))
      return false;
    // A Textured element's image (LF-5) names a document image, through an element
    // edit or a structural list (duplicate, paste, preset).
    const auto element_image_valid = [&](const std::optional<Uuid>& image) {
      return !image || valid_effect_source_reference(doc(), "lens_flare.element.image", optional_reference_value(image));
    };
    if (properties.lens_flare_element && properties.lens_flare_element->image &&
        !element_image_valid(*properties.lens_flare_element->image)) return false;
    // A list may keep an element's existing reference (even to an image since removed).
    if (properties.lens_flare_elements)
      for (const auto& element : properties.lens_flare_elements->elements) {
        const auto& current = found->lens_flare.elements;
        const auto kept = std::ranges::find(current, element.id, &LensFlareElement::id);
        if (kept != current.end() && kept->image == element.image) continue;
        if (!element_image_valid(element.image)) return false;
      }
    // An occluder is a drawn object other than the flare's own owners (whose capture
    // would include the flare itself).
    const auto occluder_valid = [&](const Uuid& object) {
      const auto owners = effect_list_owners(doc(), selection.definition);
      return valid_lens_flare_occluder_object(doc(), object) && std::ranges::find(owners, object) == owners.end();
    };
    if (properties.lens_flare_occluders)
      for (const auto& object : properties.lens_flare_occluders->add)
        if (!occluder_valid(object)) return false;
    if (properties.lens_flare_occluder && properties.lens_flare_occluder->object &&
        !occluder_valid(*properties.lens_flare_occluder->object)) return false;
    if ((properties.tone_matte_source && !valid_effect_source_reference(doc(), "tone.matte_source", optional_reference_value(*properties.tone_matte_source))) || (properties.tone_light_point && !valid_effect_source_reference(doc(), "tone.light_point", optional_reference_value(*properties.tone_light_point)))) return false;
    if ((properties.refine_matte_keep && !valid_effect_source_reference(doc(), kRefineMatteKeepSource, optional_reference_value(*properties.refine_matte_keep))) || (properties.refine_matte_remove && !valid_effect_source_reference(doc(), kRefineMatteRemoveSource, optional_reference_value(*properties.refine_matte_remove)))) return false;
    if (properties.fields) {
      const auto* graph = graph_effect_tag(doc(), selection.definition, found->id);
      if (graph ? !graph_field_layers_valid(*graph, found->id, *properties.fields)
                : !valid_effect_field_sources(doc(), found->type, *properties.fields)) return false;
    }
    if (properties.transition_luma_source && *properties.transition_luma_source &&
        !valid_effect_source_reference(doc(), EffectSourceRule::image, optional_reference_value(*properties.transition_luma_source))) return false;
    if (properties.shadow_offset && !supports_shadow_offset(found->type)) return false;
    const auto key = selection.definition.text() + '|' + found->id.text();
    if (unique.insert(key).second) located.push_back({selection.definition, &*found});
  }

  if (properties.curves && located.size() > 1) {
    const auto& proposed_master = properties.curves->channels.front();
    if (!proposed_master.empty()) {
      const auto source_owner = std::ranges::find_if(located, [&](const Located& value) {
        return std::ranges::find(value.effect->curves.channels.front(),
                   proposed_master.front().id, &SplineProfilePoint::id) !=
            value.effect->curves.channels.front().end();
      });
      if (source_owner != located.end()) std::iter_swap(located.begin(), source_owner);
    }
    const auto& source = located.front().effect->curves;
    for (std::size_t target = 1; target < located.size(); ++target)
      for (std::size_t channel = 0; channel < source.channels.size(); ++channel)
        if (located[target].effect->curves.channels[channel].size() !=
            source.channels[channel].size()) return false;
  }

  std::vector<EffectEntry> component_values;
  if (properties.has_components()) {
    const EffectEntry* curve_source{};
    if (properties.curve_channel && !properties.curve_channel->reset_to_identity) {
      const auto source = std::ranges::find_if(located, [&](const Located& value) {
        return value.effect->id == properties.curve_channel->source_effect;
      });
      if (source == located.end()) return false;
      curve_source = source->effect;
    }
    if (properties.echo_profile) {
      const auto source = std::ranges::find_if(located, [&](const Located& value) {
        return value.effect->id == properties.echo_profile->source_effect;
      });
      if (source == located.end()) return false;
      curve_source = source->effect;
    }
    component_values.reserve(located.size());
    const EffectEntry* spectral_source{};
    const EffectEntry* lens_flare_source{};
    if (properties.lens_flare_element || properties.lens_flare_elements || properties.lens_flare_group) {
      std::vector<const EffectEntry*> targets;
      for (const auto& value : located) targets.push_back(value.effect);
      lens_flare_source = lens_flare_edit_source(targets, properties);
      if (!lens_flare_source) return false;
    }
    if (properties.spectral_refraction) {
      std::vector<const EffectEntry*> targets;
      for (const auto& value : located) targets.push_back(value.effect);
      spectral_source = spectral_refraction_edit_source(targets, *properties.spectral_refraction);
      if (!spectral_source) return false;
    }
    for (const auto& value : located) {
      if (properties.reset_all_curves) {
        for (std::size_t channel = 0; channel < value.effect->curves.channels.size(); ++channel) {
          const auto& points = value.effect->curves.channels[channel];
          for (std::size_t i = 1; i + 1 < points.size(); ++i) {
            const auto prefix = effect_animation_property(value.effect->id,
                effect_curve_point_field(channel, points[i].id, {}));
            // Disabled tracks still own their point identities.
            if (std::ranges::any_of(doc().base_animation_tracks(), [&](const auto& track) {
              return track.owner == value.definition && track.property.starts_with(prefix);
            })) return false;
          }
        }
      }
      component_values.push_back(*value.effect);
      if (!prepare_effect_components(component_values.back(), properties, curve_source)) return false;
      // Object Image never reads the Rendered result of the object carrying it.
      if (const auto& image = component_values.back(); image.type == EffectType::object_image &&
          image.object_image.stage == ObjectImageStage::rendered &&
          (!image.object_image_source || *image.object_image_source == value.definition)) return false;
      if (properties.lens_flare_element || properties.lens_flare_elements || properties.lens_flare_group) {
        if (!lens_flare_source ||
            !apply_lens_flare_element_edit(*lens_flare_source, *value.effect, component_values.back(), properties)) return false;
      }
      if (properties.spectral_refraction) {
        SpectralRefractionPatch mapped;
        if (!map_spectral_refraction_patch(*spectral_source, *value.effect, *properties.spectral_refraction, mapped) ||
            !apply_spectral_refraction_patch(component_values.back().spectral_refraction, mapped)) return false;
      }
    }
  }

  bool changed_any{};
  std::vector<Uuid> changed;
  std::vector<std::pair<EffectEntry*, EffectEntry>> originals;
  originals.reserve(located.size());
  for (std::size_t located_index = 0; located_index < located.size(); ++located_index) {
    auto& value = located[located_index];
    const auto before = *value.effect;
    originals.emplace_back(value.effect, before);
    if (!component_values.empty()) *value.effect = std::move(component_values[located_index]);
    apply_projected_edit(*value.effect, properties);
    if (properties.neighborhood) apply_neighborhood_patch(value.effect->neighborhood, *properties.neighborhood);
    if (properties.dither) apply_dither_patch(value.effect->dither, *properties.dither);
    if (properties.palette) apply_palette_patch(value.effect->palette, *properties.palette);
#define MOTION_BLUR_FIELD(M) if (properties.M) value.effect->M = *properties.M;
#include "vecto/core/motion_blur_fields.inc"
#undef MOTION_BLUR_FIELD
#define ECHO_FIELD(M) if (properties.M) value.effect->M = *properties.M;
#include "vecto/core/echo_fields.inc"
#undef ECHO_FIELD
    if (properties.enabled) value.effect->enabled = *properties.enabled;
    if (properties.group) value.effect->group = *properties.group;
    if (properties.group_name) value.effect->group_name = *properties.group_name;
    if (properties.group_input) value.effect->group_input = *properties.group_input;
    if (properties.group_composition) value.effect->group_composition = *properties.group_composition;
    if (properties.opacity) value.effect->opacity = *properties.opacity;
    if (properties.fields) value.effect->fields = *properties.fields;
    if (properties.group_opacity) value.effect->group_opacity = *properties.group_opacity;
    if (properties.repeat) apply_repeat_patch(value.effect->repeat, *properties.repeat);
    if (properties.effect_only) value.effect->effect_only = *properties.effect_only;
    if (properties.blur_radius) value.effect->blur_radius = *properties.blur_radius;
    if (properties.directional_distance)
      value.effect->directional_distance = *properties.directional_distance;
    if (properties.directional_angle)
      value.effect->directional_angle = *properties.directional_angle;
    if (properties.radial_blur_mode)
      value.effect->radial_blur_mode = *properties.radial_blur_mode;
    if (properties.blur_color_space)
      value.effect->blur_color_space = *properties.blur_color_space;
    if (properties.blur_protect_alpha)
      value.effect->blur_protect_alpha = *properties.blur_protect_alpha;
    if (properties.radial_blur_distance)
      value.effect->radial_blur_distance = *properties.radial_blur_distance;
    if (properties.radial_blur_center_x) value.effect->radial_blur_center_x = *properties.radial_blur_center_x;
    if (properties.radial_blur_sharp) value.effect->radial_blur_sharp = *properties.radial_blur_sharp;
    if (properties.radial_blur_center_y) value.effect->radial_blur_center_y = *properties.radial_blur_center_y;
    if (properties.path_blur_source)
      value.effect->path_blur_source = *properties.path_blur_source;
    if (properties.path_blur_distance)
      value.effect->path_blur_distance = *properties.path_blur_distance;
    if (properties.path_blur_radius)
      value.effect->path_blur_radius = *properties.path_blur_radius;
    if (properties.path_blur_strength)
      value.effect->path_blur_strength = *properties.path_blur_strength;
    if (properties.film_grain_amount)
      value.effect->film_grain_amount = *properties.film_grain_amount;
    if (properties.film_grain_size)
      value.effect->film_grain_size = *properties.film_grain_size;
    if (properties.film_grain_roughness)
      value.effect->film_grain_roughness = *properties.film_grain_roughness;
    if (properties.film_grain_softness)
      value.effect->film_grain_softness = *properties.film_grain_softness;
    if (properties.film_grain_monochromatic)
      value.effect->film_grain_monochromatic = *properties.film_grain_monochromatic;
    if (properties.film_grain_color_amount)
      value.effect->film_grain_color_amount = *properties.film_grain_color_amount;
    if (properties.film_grain_shadows)
      value.effect->film_grain_shadows = *properties.film_grain_shadows;
    if (properties.film_grain_midtones)
      value.effect->film_grain_midtones = *properties.film_grain_midtones;
    if (properties.film_grain_highlights)
      value.effect->film_grain_highlights = *properties.film_grain_highlights;
    if (properties.film_grain_seed)
      value.effect->film_grain_seed = *properties.film_grain_seed;
    if (properties.film_grain_evolution)
      value.effect->film_grain_evolution = *properties.film_grain_evolution;
    if (properties.film_grain_mapping)
      value.effect->film_grain_mapping = *properties.film_grain_mapping;
    if (properties.film_grain_seamless)
      value.effect->film_grain_seamless = *properties.film_grain_seamless;
    if (properties.noise_deform_amount)
      value.effect->noise_deform_amount =
          *properties.noise_deform_amount;
    if (properties.noise_deform_noise)
      value.effect->noise_deform_noise =
          *properties.noise_deform_noise;
    if (properties.pixelate_size)
      value.effect->pixelate_size = *properties.pixelate_size;
    if (properties.switch_index) value.effect->switch_index = *properties.switch_index;
    apply_chromatic_edit(*value.effect, properties);
    if (properties.spread_radius) value.effect->spread_radius = *properties.spread_radius;
    if (properties.shadow_offset) value.effect->shadow_offset = *properties.shadow_offset;
    if (properties.shadow_color) value.effect->shadow_color = *properties.shadow_color;
    if (properties.shadow_opacity) value.effect->shadow_opacity = *properties.shadow_opacity;
    if (properties.blend_mode) value.effect->blend_mode = *properties.blend_mode;
    if (properties.wrap_edges) value.effect->wrap_edges = *properties.wrap_edges;
    if (properties.adjustment_mix) value.effect->adjustment_mix = *properties.adjustment_mix;
    if (properties.hue_shift) value.effect->hue_shift = *properties.hue_shift;
    if (properties.saturation) value.effect->saturation = *properties.saturation;
    if (properties.luminance) value.effect->luminance = *properties.luminance;
    if (properties.colorize) value.effect->colorize = *properties.colorize;
    if (properties.colorize_hue) value.effect->colorize_hue = *properties.colorize_hue;
    if (properties.colorize_saturation)
      value.effect->colorize_saturation = *properties.colorize_saturation;
    if (properties.brightness) value.effect->brightness = *properties.brightness;
    if (properties.contrast) value.effect->contrast = *properties.contrast;
    if (properties.gamma) value.effect->gamma = *properties.gamma;
    if (properties.linear_light) value.effect->linear_light = *properties.linear_light;
    if (properties.levels) value.effect->levels = *properties.levels;
    if (properties.curves) {
      value.effect->curves = *properties.curves;
      if (located_index > 0) {
        const auto& source = originals.front().second.curves;
        for (std::size_t channel = 0; channel < value.effect->curves.channels.size(); ++channel) {
          auto& destination = value.effect->curves.channels[channel];
          const auto& source_before = source.channels[channel];
          const auto& target_before = before.curves.channels[channel];
          for (auto& point : destination) {
            const auto source_point = std::ranges::find(
                source_before, point.id, &SplineProfilePoint::id);
            if (source_point == source_before.end()) point.id = make_uuid_v7();
            else point.id = target_before[static_cast<std::size_t>(
                source_point - source_before.begin())].id;
          }
        }
      }
    }
    if (before != *value.effect) {
      changed_any = true;
      for (const auto& owner : effect_list_owners(doc(), value.definition)) append_unique(changed, owner);
    }
  }
  // A validated component no-op is accepted, but does not dirty/evaluate/history.
  // This distinguishes it from invalid partial patches at the Editor boundary.
  if (!changed_any) return properties.has_components();
    if ((properties.group || properties.group_input || properties.group_composition || properties.repeat || properties.transition_luma_source || properties.object_image_source || properties.keyer_clean_plate || properties.keyer_solid_source || properties.keyer_garbage_source || properties.lens_source || properties.fx_reference_source || properties.st_map_source || properties.texture_source || properties.focus_blur_source || properties.surface_source || properties.surface_reflection_source || properties.light_wrap_source || properties.lens_flare_dirt_image || properties.tone_matte_source || properties.refine_matte_keep || properties.refine_matte_remove || properties.mask || properties.mask_source || properties.mask_target || properties.curves || properties.curve_channel || properties.reset_all_curves || properties.echo_profile) && !doc().finite()) {
    for (auto& [target, original] : originals) *target = std::move(original);
    return false;
  }
  doc().mark_changed(std::move(changed), false);
  return true;
}

}  // namespace vecto::core
