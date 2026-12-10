#include "vecto/core/interaction_trace.hpp"
#include "displayed_owner_inputs.hpp"
#include "effect_property_match.hpp"
#include "hsv_curve_editing.hpp"
#include "auto_gain_curve_editing.hpp"
#include "swirl_curve_editing.hpp"
#include "light_wrap_curve_editing.hpp"
#include "distance_falloff_editing.hpp"
#include "morphology_profile_editing.hpp"
#include "spectral_refraction_editing.hpp"
#include "lens_flare_editing.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/length_properties.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/lens_blur_presets.hpp"
#include <optional>
#include <utility>

namespace vecto::core {
namespace {
ActionResult success() { return {true, {}}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }
#include "fx_group_animation_edit.inc"

std::optional<EffectSelection> locate_effect(const Document& document,
                                             const Uuid& effect) {
  for (const auto& definition : document.appearance.style_definitions())
    if (std::ranges::find(definition.effects, effect, &EffectEntry::id) !=
        definition.effects.end()) return EffectSelection{definition.id, effect};
  // An FX node of an object's graph: its list belongs to the object (graph_effects.hpp).
  if (const auto object = graph_effect_object(document, effect)) return EffectSelection{*object, effect};
  return std::nullopt;
}

bool properties_match(const Document& document,
                      const std::vector<EffectSelection>& selections,
                      const EffectProperties& properties) {
  if (selections.empty()) return false;
  return std::ranges::all_of(selections, [&](const EffectSelection& selection) {
    const auto* effects = document.effects.effect_entries(selection.definition, selection.effect);
    const auto found = effects ? std::ranges::find(
        *effects, selection.effect, &EffectEntry::id)
        : std::vector<EffectEntry>::const_iterator{};
    return effects && found != effects->end() && effect_properties_match(*found, properties);
  });
}

// The owners whose displayed values an edit maps profiles, levels and noise from (helpers read them
// only once their property is part of the edit): the edited effects' definitions and the primary
// effects profile edits name, normally edited ones.
std::vector<Uuid> displayed_effect_owners(const Document& source, const std::vector<EffectSelection>& effects,
                                          const EffectProperties& p) {
  std::vector<Uuid> owners;
  const auto add = [&](const Uuid& owner) {
    if (std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
  };
  for (const auto& effect : effects) add(effect.definition);
  for (const auto* effect : {p.curve_channel ? &p.curve_channel->source_effect : nullptr,
           p.echo_profile ? &p.echo_profile->source_effect : nullptr,
           p.bevel_profile ? &p.bevel_profile->source_effect : nullptr,
           p.contour_remap ? &p.contour_remap->source_effect : nullptr,
           p.auto_gain_remap ? &p.auto_gain_remap->source_effect : nullptr,
           p.swirl_remap ? &p.swirl_remap->source_effect : nullptr,
           p.light_wrap_falloff ? &p.light_wrap_falloff->source_effect : nullptr,
           p.distance_falloff ? &p.distance_falloff->source_effect : nullptr,
           p.morphology_profile ? &p.morphology_profile->source_effect : nullptr,
            p.surface_response ? &p.surface_response->source_effect : nullptr,
            p.hsv_curve ? &p.hsv_curve->source_effect : nullptr,
           p.organic_source_remap ? &p.organic_source_remap->source_effect : nullptr})
    if (effect)
      if (const auto located = locate_effect(source, *effect)) add(located->definition);
  return owners;
}
#include "effect_levels_animation_editor.inc"
#include "effect_reference_animation_edit.inc"
#include "noise_animation_edit.inc"
#include "noise_texture_ramp_edit.inc"
#include "effect_curve_animation_edit.inc"
#include "effect_curve_endpoint_edit.inc"
#include "effect_echo_animation_edit.inc"
#include "effect_bevel_animation_edit.inc"
#include "effect_contour_animation_edit.inc"
#include "effect_surface_animation_edit.inc"
#include "effect_organic_flow_animation_edit.inc"
}  // namespace

ActionResult EffectCommands::add_effect(const Uuid& target, EffectType type,
                                        std::size_t index, const std::vector<EffectSelection>& selection, bool append_to_group) {
  if (editor_.session_.transaction) return failure("cannot add an effect during another transaction");
  if (!editor_.session_.document_open) return failure("cannot add an effect to a closed document");
  const auto before = editor_.snapshot();
  const auto* incoming = type == EffectType::spectral_refraction ? &editor_.evaluation_.evaluator().scene() : nullptr;
  // NaN Cleanup goes first: a defect spreads through every FX that blurs or resamples it.
  if (type == EffectType::nan_cleanup && index == static_cast<std::size_t>(-1) && selection.empty() && !append_to_group)
    index = 0;
  const auto created = editor_.session_.document.effects.add_effect(target, type, index, selection, append_to_group);
  if (created.text().empty())
    return failure("Select an editable Style or drawable owner. Mask FX accept spatial and color processing; temporal FX belong on the source object.");
  if (incoming && !initialize_spectral_refraction_lights(editor_.session_.document, *incoming, {created}, editor_.session_.selection.primary)) {
    editor_.restore(before); return failure("Spectral Refraction light initialization was rejected");
  }
  if (!editor_.session_.document.fx_branch_sources().empty() && !editor_.session_.document.finite()) {
    editor_.restore(before);
    return failure("This change would create a cyclic dependency between FX branches. Nothing was changed.");
  }
  editor_.session_.selected_effect = locate_effect(editor_.session_.document, created);
  (void)editor_.point_tags.select_point_selection_tag(std::nullopt);
  editor_.tools_.widget_mode = CanvasWidgetMode::parameter_widgets;
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  editor_.evaluate();
  editor_.push_history("Add " + std::string(effect_type_display_name(type)), before);
  return success();
}

ActionResult EffectCommands::add_dither_palette_source(const std::vector<EffectSelection>& effects) {
  return editor_.structural_action("Add Color Palette Source", [&] {
    if (effects.empty()) return false;
    auto candidate = editor_.session_.document;
    bool added = false;
    for (const auto& selection : effects) {
      const auto* entries = candidate.effects.effect_entries(selection.definition, selection.effect);
      if (!entries) return false;
      auto target = std::ranges::find(*entries, selection.effect, &EffectEntry::id);
      if (target == entries->end() || target->type != EffectType::dither) return false;
      const auto group = target->group;
      bool found = false;
      for (auto it = target; it != entries->begin();) {
        --it;
        if (it->group == group && it->enabled && it->type == EffectType::color_palette) { found = true; break; }
      }
      if (found) continue;
      const auto index = static_cast<std::size_t>(target - entries->begin());
      const auto id = candidate.effects.add_effect(selection.definition, EffectType::color_palette, index);
      if (id.text().empty()) return false;
      entries = candidate.effects.effect_entries(selection.definition, selection.effect);
      const auto inserted = std::ranges::find(*entries,id,&EffectEntry::id);
      if (inserted->group != group && !candidate.effects.set_effect_properties({{selection.definition,id}},
          {.group = std::optional<std::optional<Uuid>>{std::in_place,group}})) return false;
      added = true;
    }
    if (!added) return false;
    editor_.session_.document = std::move(candidate);
    return true;
  });
}
#include "light_ray_occluder_edit.inc"

namespace {

// One editable preset per FX, created beside its owner and assigned to its aperture.
bool assign_aperture_preset(Document& document, const std::vector<EffectSelection>& effects, std::size_t preset,
                            bool auto_key, std::int32_t frame) {
  if (effects.empty() || preset >= lens_blur_preset_names.size()) return false;
  auto candidate = document;
  std::vector<EffectSelection> visited;
  for (const auto& effect : effects) {
    if (std::ranges::find(visited, effect) != visited.end()) continue;
    visited.push_back(effect);
    const auto owners = candidate.appearance.style_owners(effect.definition);
    const auto* board = owners.empty() ? &candidate.artboard() : candidate.owning_artboard(owners.front());
    if (!board) return false;
    const auto source = create_lens_blur_preset(candidate, board->id, preset);
    EffectProperties properties; properties.lens_source = source;
    if (source.text().empty() || !prepare_effect_reference_edit(candidate, document, effect, properties, auto_key, frame) ||
        !candidate.effects.set_effect_properties({effect}, properties)) return false;
  }
  if (!candidate.finite()) return false;
  document = std::move(candidate);
  return true;
}

}  // namespace

ActionResult EffectCommands::set_lens_blur_preset(const std::vector<EffectSelection>& effects, std::size_t preset) {
  return editor_.structural_action("Set Lens Blur Aperture", [&] {
    return assign_aperture_preset(editor_.session_.document, effects, preset, editor_.timeline_.auto_key,
                                  editor_.timeline_.current_frame);
  });
}

ActionResult EffectCommands::set_focus_blur_aperture_preset(const std::vector<EffectSelection>& effects, std::size_t preset) {
  return editor_.structural_action("Set Depth of Field Aperture", [&] {
    return assign_aperture_preset(editor_.session_.document, effects, preset, editor_.timeline_.auto_key,
                                  editor_.timeline_.current_frame);
  });
}

ActionResult EffectCommands::add_effect(const std::vector<Uuid>& targets,
                                        EffectType type) {
  if (editor_.session_.transaction) return failure("cannot add effects during another transaction");
  if (!editor_.session_.document_open) return failure("cannot add effects to a closed document");
  const auto before = editor_.snapshot();
  const auto* incoming = type == EffectType::spectral_refraction ? &editor_.evaluation_.evaluator().scene() : nullptr;
  const auto created = editor_.session_.document.effects.add_effects(targets, type);
  if (created.empty()) return failure("multi-target effect add rolled back");
  if (incoming && !initialize_spectral_refraction_lights(editor_.session_.document, *incoming, created, editor_.session_.selection.primary)) {
    editor_.restore(before); return failure("Spectral Refraction light initialization was rejected");
  }
  editor_.session_.selected_effect = locate_effect(editor_.session_.document, created.back());
  (void)editor_.point_tags.select_point_selection_tag(std::nullopt);
  editor_.tools_.widget_mode = CanvasWidgetMode::parameter_widgets;
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  editor_.evaluate();
  editor_.push_history("Add " + std::string(effect_type_display_name(type)), before);
  return {true, std::to_string(created.size()) + " eligible targets"};
}

ActionResult EffectCommands::duplicate_effect(const Uuid& target, const Uuid& effect,
                                              std::size_t index) {
  if (editor_.session_.transaction) return failure("cannot duplicate an effect during another transaction");
  const auto before = editor_.snapshot();
  const auto created = editor_.session_.document.effects.duplicate_effect(target, effect, index);
  if (created.text().empty())
    return failure("effect duplicate was rejected without mutation");
  if (!editor_.session_.document.fx_branch_sources().empty() && !editor_.session_.document.finite()) {
    editor_.restore(before);
    return failure("This change would create a cyclic dependency between FX branches. Nothing was changed.");
  }
  editor_.session_.selected_effect = locate_effect(editor_.session_.document, created);
  editor_.tools_.widget_mode = CanvasWidgetMode::parameter_widgets;
  editor_.evaluate();
  editor_.push_history("Duplicate Effect", before);
  return success();
}

namespace {
// A Style left without fills, strokes and FX loses its now-empty tags.
void remove_empty_style_tags(Document& document, const Uuid& definition) {
  auto& appearance = document.appearance;
  const auto* style = appearance.find_style_definition(definition);
  if (!style || !style->entries.empty() || !style->effects.empty()) return;
  std::vector<Uuid> empty_tags;
  for (const auto& value : appearance.style_tags())
    if (value.definition == definition) empty_tags.push_back(value.id);
  for (const auto& id : empty_tags) (void)appearance.delete_style_tag(id);
}
}  // namespace

ActionResult EffectCommands::delete_effect(const Uuid& target, const Uuid& effect) {
  return editor_.structural_action("Delete Effect", [&] {
    auto& document = editor_.session_.document;
    const auto* tag = document.appearance.find_style_tag(target);
    const Uuid definition = tag ? tag->definition : target;
    if (!document.effects.delete_effect(target, effect)) return false;
    remove_empty_style_tags(document, definition);
    return true;
  });
}

ActionResult EffectCommands::delete_effects(const std::vector<EffectSelection>& effects) {
  return editor_.structural_action(effects.size() == 1 ? "Delete Effect" : "Delete Effects", [&] {
    auto candidate = editor_.session_.document;
    bool removed{};
    for (const auto& selection : effects) {
      // A selected group already took its selected children with it.
      const auto* entries = candidate.effects.effect_entries(selection.definition, selection.effect);
      if (!entries || std::ranges::find(*entries, selection.effect, &EffectEntry::id) == entries->end()) continue;
      if (!candidate.effects.delete_effect(selection.definition, selection.effect)) return false;
      removed = true;
    }
    if (!removed) return false;
    for (const auto& selection : effects) remove_empty_style_tags(candidate, selection.definition);
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

ActionResult EffectCommands::ungroup_effects(const std::vector<EffectSelection>& effects) {
  return editor_.structural_action("Ungroup Effects", [&] {
    if (effects.empty()) return false;
    auto candidate = editor_.session_.document;
    for (const auto& effect : effects)
      if (!candidate.effects.ungroup_effect(effect.definition, effect.effect)) return false;
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

ActionResult EffectCommands::add_fx_step(const Uuid& definition, const Uuid& group) {
  if (editor_.session_.transaction) return failure("cannot add a Step during another transaction");
  const auto before = editor_.snapshot();
  const auto created = editor_.session_.document.effects.add_fx_step(definition, group);
  if (created.text().empty()) return failure("Steps belong to an editable FX Group");
  if (!editor_.session_.document.fx_branch_sources().empty() && !editor_.session_.document.finite()) {
    editor_.restore(before);
    return failure("This change would create a cyclic dependency between FX branches. Nothing was changed.");
  }
  editor_.session_.selected_effect = locate_effect(editor_.session_.document, created);
  editor_.evaluate();
  editor_.push_history("Add Step", before);
  return success();
}

ActionResult EffectCommands::move_effect(const Uuid& target, const Uuid& effect,
                                         std::size_t index) {
  return editor_.structural_action("Reorder Effect", [&] {
    return editor_.session_.document.effects.move_effect(target, effect, index);
  });
}

#include "effect_stack_move.inc"

ActionResult EffectCommands::set_effect_enabled(const Uuid& target, const Uuid& effect,
                                                bool enabled) {
  if (auto refusal = selected_layer_base_write_refusal(editor_.session_.document); !refusal.empty())
    return failure(std::move(refusal));
  const auto* definition=editor_.session_.document.appearance.find_style_definition(target);
  const auto* tag=editor_.session_.document.appearance.find_style_tag(target);
  if (!definition && tag) definition=editor_.session_.document.appearance.find_style_definition(tag->definition);
  // An FX node of an object's graph is owned by the object (graph_effects.hpp).
  Uuid owner = definition ? definition->id : Uuid{};
  if (owner.empty() && graph_effect_tag(editor_.session_.document, target, effect)) owner = target;
  if (owner.empty()) return failure("effect definition is missing");
  return set_effect_properties({{owner,effect}},{.enabled=enabled},enabled ? "Enable Effect" : "Bypass Effect");
}

ActionResult EffectCommands::set_effect_properties(
    const std::vector<EffectSelection>& effects,
    const EffectProperties& properties, std::string label, bool preserve_shadow_alpha) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (auto refusal = selected_layer_base_write_refusal(editor_.session_.document); !refusal.empty())
    return failure(std::move(refusal));
  if (spectral_refraction_color_only(properties)) {
    const auto& source = preserve_shadow_alpha ? editor_.session.evaluated_document() : editor_.session_.document;
    const auto colors = spectral_refraction_color_values(source, effects, *properties.spectral_refraction, preserve_shadow_alpha);
    if (!colors) return failure("select corresponding Spectral Refraction lights");
    return editor_.colors.edit_color_values(*colors, std::move(label));
  }
  if (properties.shadow_color && properties == EffectProperties{.shadow_color = properties.shadow_color}) {
    std::vector<AnimationSample> colors;
    for (const auto& effect : effects) {
      const auto property = effect_animation_property(effect.effect, "shadow_color");
      auto color = *properties.shadow_color;
      if (preserve_shadow_alpha) {
        const auto value = animation_base_value(editor_.session.evaluated_document(), effect.definition, property);
        if (!value || !std::holds_alternative<Color>(*value)) return failure("Effect color is unavailable");
        color.alpha = std::get<Color>(*value).alpha;
      }
      colors.push_back({{}, effect.definition, property, color});
    }
    return editor_.colors.edit_color_values(colors, std::move(label));
  }
  if (properties.palette && !properties.palette->count &&
      properties == EffectProperties{.palette = properties.palette}) {
    std::vector<AnimationSample> colors;
    for (const auto& effect : effects) {
#define PALETTE_COLOR(INDEX, DEFAULT) \
      if (properties.palette->color##INDEX) colors.push_back({{}, effect.definition, \
          effect_animation_property(effect.effect, "palette.color" #INDEX), *properties.palette->color##INDEX});
#include "vecto/core/palette_color_fields.inc"
#undef PALETTE_COLOR
    }
    if (!colors.empty()) return editor_.colors.edit_color_values(colors, std::move(label));
  }
  const auto before=editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  Document candidate=editor_.session_.document;
  if (properties.branch_source && !candidate.register_fx_branch_source(*properties.branch_source))
    return failure("FX branch source is unavailable or no longer belongs to the selected object");
  const auto displayed_owners = [&](const Document& source) { return displayed_effect_owners(source, effects, properties); };
  const DisplayedOwnerInputs displayed_document{editor_, displayed_owners};
  const bool curve_endpoints=properties.curve_channel &&
      curve_endpoint_correspondence(displayed_document.get(),effects,properties);
  if (properties.swirl_remap || properties.light_wrap_falloff || properties.distance_falloff || properties.morphology_profile || properties.light_wrap_source || properties.light_wrap_point || properties.tone_matte_source || properties.tone_light_point || properties.refine_matte_keep || properties.refine_matte_remove || properties.speed_lines_center || properties.speed_lines_path || properties.lens_flare_light || properties.lens_flare_dirt_image || properties.lens_flare_occluder || properties.vignette_source || properties.auto_gain_remap || properties.hsv_curve || properties.organic_source_remap || properties.organic_flow_noise || properties.organic_flow_noise_settings ||
      properties.keyer_clean_plate || properties.keyer_solid_source || properties.keyer_garbage_source ||
      properties.fx_reference_source || properties.object_image_source || properties.st_map_source || properties.texture_source || properties.focus_blur_source || properties.surface_response || properties.surface_source || properties.surface_reflection_source ||
      properties.contour_remap || properties.contour_stops || properties.contour_stop ||
      properties.ramp_arrangement || properties.ramp_sampling || properties.ramp_sample_count ||
      properties.lens_source || properties.mask_source || properties.texture_noise || properties.texture_noise_settings || properties.texture_stops || properties.texture_stop ||
      curve_endpoints || properties.echo_profile || properties.bevel_profile || properties.path_blur_source || properties.transition_shape_source ||
      properties.transition_luma_source || properties.slice_source || properties.coordinate_space_source || properties.transition_noise || properties.transition_noise_settings ||
      preserve_shadow_alpha || properties.levels || properties.levels_channel || properties.noise_deform_noise || properties.noise_deform_settings) {
    if (effects.empty() || (preserve_shadow_alpha && !properties.shadow_color)) return failure("select compatible effect parameters");
    std::optional<std::vector<SplineProfilePoint>> primary_remap;
    std::vector<EffectSelection> visited;
    for (const auto& effect : effects) {
      if(std::ranges::find(visited,effect)!=visited.end()) continue;
      visited.push_back(effect);
      auto next=properties;
      if (next.swirl_remap && !SwirlCurveEditing::map(displayed_document.get(), effects, effect, *next.swirl_remap))
        return failure("Swirl remap needs corresponding points; use Reset or Paste for explicit replacement");
      if (next.light_wrap_falloff && !LightWrapCurveEditing::map(displayed_document.get(), effects, effect, *next.light_wrap_falloff))
        return failure("Light Wrap falloff needs corresponding points; use Reset or Paste for explicit replacement");
      if (next.distance_falloff && !DistanceFalloffEditing::map(displayed_document.get(), effects, effect, *next.distance_falloff))
        return failure("Distance Falloff needs corresponding points; use Reset or Paste for explicit replacement");
      if (next.morphology_profile && !MorphologyProfileEditing::map(displayed_document.get(), effects, effect, *next.morphology_profile))
        return failure("Erode / Dilate Falloff Profile needs corresponding points; use Reset or Paste for explicit replacement");
      if (next.auto_gain_remap && !AutoGainCurveEditing::map(displayed_document.get(), effects, effect, *next.auto_gain_remap))
        return failure("Auto Gain remap needs corresponding points; use Reset or Paste for explicit replacement");
      if (next.hsv_curve && !HsvCurveEditing::map(displayed_document.get(), effects, effect, *next.hsv_curve))
        return failure("HSV curve edit needs corresponding points; use Reset or Paste for explicit replacement");
      if(curve_endpoints && !prepare_curve_endpoint_edit(displayed_document.get(),effects,effect,next))
        return failure("Different Curves point counts support endpoint edits only; select matching profiles to edit interiors or topology");
      if(!prepare_echo_profile_edit(displayed_document,effects,effect,next))
        return failure("Different Echo point counts support endpoint edits or an explicit two-endpoint reset only");
      if(!prepare_bevel_profile_edit(displayed_document,effects,effect,next))
        return failure("Different Bevel point counts support endpoint edits or an explicit two-endpoint reset only");
      if(!prepare_contour_remap_edit(displayed_document,effects,effect,next))
        return failure("Different Contour remap point counts support endpoint edits or an explicit two-endpoint reset only");
      if(!prepare_surface_response_edit(displayed_document,effects,effect,next))
        return failure("Different Surface Map response point counts support endpoint edits or an explicit two-endpoint reset only");
      if (!prepare_organic_remap_edit(displayed_document,effects,effect,next))
        return failure("Different Organic Flow remap point counts support endpoint edits or an explicit two-endpoint reset only");
      if (!prepare_effect_reference_edit(candidate, editor_.session_.document, effect, next, editor_.timeline_.auto_key, editor_.timeline_.current_frame))
        return failure("Effect source edit rejected: select a compatible live source or None, and check shared Style locks");
      if ((properties.texture_stops || properties.texture_stop || properties.contour_stops || properties.contour_stop ||
          properties.ramp_arrangement || properties.ramp_sampling || properties.ramp_sample_count) && !prepare_effect_ramp_edit(candidate, editor_.session_.document, displayed_document.get(),
          effects.front(), effect, editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation, next))
        return failure("FX ramp edit rejected: match stop counts and retain animated stops");
      if(properties.organic_flow_noise || properties.organic_flow_noise_settings || properties.texture_noise || properties.texture_noise_settings || properties.noise_deform_noise || properties.noise_deform_settings || properties.transition_noise || properties.transition_noise_settings) {
        const bool organic = properties.organic_flow_noise.has_value() || properties.organic_flow_noise_settings.has_value();
        const bool transition = properties.transition_noise.has_value() || properties.transition_noise_settings.has_value();
        const bool texture = properties.texture_noise.has_value() || properties.texture_noise_settings.has_value();
        const auto address=effect_animation_property(effect.effect,"noise.");
        auto field=std::string_view(address);
        const auto* base=effect_animation_target(editor_.session_.document,effect.definition,field);
        field=address;
        const auto* displayed=effect_animation_target(displayed_document.get(),effect.definition,field);
        if(!base || !displayed || base->type!=(organic ? EffectType::organic_flow : texture ? EffectType::noise : transition ? EffectType::transition : EffectType::noise_deform))
          return failure("Noise effect is missing");
        const auto& base_noise = organic ? base->organic_flow.noise : texture ? base->noise_texture.noise : transition ? base->transition_noise : base->noise_deform_noise;
        const auto& displayed_noise = organic ? displayed->organic_flow.noise : texture ? displayed->noise_texture.noise : transition ? displayed->transition_noise : displayed->noise_deform_noise;
        auto patch=organic ? properties.organic_flow_noise_settings : texture ? properties.texture_noise_settings : transition ? properties.transition_noise_settings : properties.noise_deform_settings;
        if(patch && patch->remap) {
          if(!primary_remap) primary_remap=displayed_noise.remap;
          patch->remap=corresponding_profile_edit(*primary_remap,displayed_noise.remap,*patch->remap,
              visited.size()==1,patch->remap_replace_values,true);
          if(!patch->remap) return failure("Different Noise point counts support endpoint edits or an explicit two-endpoint reset only");
        }
        ScalarNoiseSettings result;
        if(!prepare_noise_animation_edit(candidate,effect.definition,address,base_noise,displayed_noise,
              organic ? properties.organic_flow_noise : texture ? properties.texture_noise : transition ? properties.transition_noise : properties.noise_deform_noise,patch,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation,result))
          return failure("Noise edit rejected: check locks, profile bounds, retained animated point IDs and coupled Output/Metric keys");
        if (organic) { next.organic_flow_noise_settings.reset(); next.organic_flow_noise=std::move(result); }
        else if (texture) { next.texture_noise_settings.reset(); next.texture_noise=std::move(result); }
        else if (transition) { next.transition_noise_settings.reset(); next.transition_noise=std::move(result); }
        else { next.noise_deform_settings.reset(); next.noise_deform_noise=std::move(result); }
      }
      if (preserve_shadow_alpha) {
        const auto value=animation_base_value(displayed_document.get(),effect.definition,effect_animation_property(effect.effect,"shadow_color"));
        if (!value || !std::holds_alternative<Color>(*value)) return failure("effect color is unavailable");
        next.shadow_color->alpha=std::get<Color>(*value).alpha;
      }
      if (!prepare_animated_level_edit(candidate,displayed_document,effect,next,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
        return failure("Levels edit rejected: check the sampled input interval and locks");
      if (!candidate.effects.set_effect_properties({effect},next) && !properties_match(candidate,{effect},next))
        return failure("Effect edit rejected: the source or input change may create a cyclic dependency. A branch cannot read output that depends on itself, including through Previous Result or a retained animation key. Check source references and group order.");
      if(curve_endpoints && !prepare_curve_animation(candidate,editor_.session_.document,displayed_document,{effect},next,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
        return failure("Curve endpoint edit rejected: check locks and key coupled handles before changing their base constraints");
    }
  } else if (!candidate.effects.set_effect_properties(effects,properties) && !properties_match(candidate,effects,properties))
    return failure("effect property edit was rejected without partial mutation");
  if(!curve_endpoints && !prepare_curve_animation(candidate,editor_.session_.document,displayed_document,effects,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Curve animation edit rejected: retain animated points and key coupled handles before changing their base constraints");
  if(!prepare_echo_animation(candidate,editor_.session_.document,displayed_document,effects,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Echo curve edit rejected: retain animated points and valid authored handles");
  if(!prepare_bevel_animation(candidate,editor_.session_.document,displayed_document,effects,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Bevel profile edit rejected: retain animated points and valid authored handles");
  if(!prepare_contour_animation(candidate,editor_.session_.document,displayed_document,effects,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Contour remap edit rejected: retain animated points and valid authored handles");
  if (properties.hsv_curve && !HsvCurveEditing::animate(candidate, editor_.session_.document, displayed_document.get(),
      effects, *properties.hsv_curve, editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation))
    return failure("HSV curve edit rejected: retain animated points and valid handles");
  if (properties.auto_gain_remap && !AutoGainCurveEditing::animate(candidate, editor_.session_.document, displayed_document.get(),
      effects, editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation))
    return failure("Auto Gain remap rejected: retain animated points and valid authored handles");
  if (properties.swirl_remap && !SwirlCurveEditing::animate(candidate, editor_.session_.document, displayed_document.get(),
      effects, editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation))
    return failure("Swirl remap rejected: retain animated points and valid authored handles");
  if (properties.light_wrap_falloff && !LightWrapCurveEditing::animate(candidate, editor_.session_.document, displayed_document.get(),
      effects, editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation))
    return failure("Light Wrap falloff rejected: retain animated points and valid authored handles");
  if (properties.distance_falloff && !DistanceFalloffEditing::animate(candidate, editor_.session_.document, displayed_document.get(),
      effects, editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation))
    return failure("Distance Falloff rejected: retain animated points and valid authored handles");
  if (properties.morphology_profile && !MorphologyProfileEditing::animate(candidate, editor_.session_.document, displayed_document.get(),
      effects, editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation))
    return failure("Erode / Dilate Falloff Profile rejected: retain animated points and valid authored handles");
  if(!prepare_surface_animation(candidate,editor_.session_.document,displayed_document,effects,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Surface Map response edit rejected: retain animated points and valid authored handles");
  if (!prepare_organic_remap_animation(candidate,editor_.session_.document,displayed_document,effects,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Organic Flow remap edit rejected: retain animated points and valid authored handles");
  std::vector<AnimationPropertyAddress> addresses;
  if (properties.spectral_refraction && !stage_spectral_refraction_animation(candidate, editor_.session_.document,
      effects, *properties.spectral_refraction, editor_.timeline_.auto_key, editor_.timeline_.current_frame,
      editor_.timeline_.default_interpolation)) return failure("Spectral Refraction edit rejected: select corresponding lights and valid values");
  bool group_keys_valid = true;
  for (const auto& effect : effects) {
    const auto add=[&](bool present,std::string_view field) {
      if (!present) return;
      bool handled{};
      if (!stage_effect_component_key(candidate, editor_.session_.document, effect, field, editor_.timeline_.auto_key, editor_.timeline_.current_frame,
                              editor_.timeline_.default_interpolation, handled)) group_keys_valid = false;
      if (!handled) addresses.push_back({effect.definition,effect_animation_property(effect.effect,field)});
    };
    const auto& p=properties;
#define FIELD(ID, MEMBER, EDIT, ELIGIBLE, LOW, HIGH) add(bool(EDIT),ID);
#include "vecto/core/effect_animation_fields.inc"
#undef FIELD
    if (p.lens_flare_element)
      for (const auto& field : lens_flare_element_edit_fields(editor_.session_.document, effect, *p.lens_flare_element))
        add(true, field);
    if (p.lens_flare_group)
      for (const auto& field : lens_flare_group_edit_fields(editor_.session_.document, effect, *p.lens_flare_group))
        add(true, field);
    if (p.neighborhood) for (std::size_t i = 0; i < kNeighborhoodCells; ++i) {
      add(p.neighborhood->weights[i].has_value(), neighborhood_cell_field(i));
      add(p.neighborhood->enabled[i].has_value(), neighborhood_cell_field(i, true));
    }
  }
  if (!group_keys_valid || !editor_.key_component_edits(candidate,addresses)) return failure("effect animation edit rejected atomically");
  if (!candidate.fx_branch_sources().empty() && !candidate.finite())
    return failure("FX edit would create a cyclic dependency or an unavailable branch source. Check Previous Result, group order, and source keys; the edit was not applied.");
  if (candidate == editor_.session_.document) return success();
  std::vector<Uuid> owners; for (const auto& effect : effects) owners.push_back(effect.definition);
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  // Discarding redo history prunes sampled intent. Publish history first so the
  // displayed FX fields retain the newly keyed frame after an edit following Undo.
  if (before) editor_.push_history(std::move(label), *before);
  editor_.evaluate();
  return success();
}

ActionResult EvaluationCommands::request_evaluation_quality(
    EvaluationQuality quality, std::optional<std::uint64_t> expected_generation) {
  if (expected_generation && *expected_generation != editor_.session_.document.mutation_revision())
    return failure("quality request generation was superseded");
  editor_.evaluation_.set_quality(quality);
  const double trace_begin = interaction_trace_now();
  editor_.evaluate();
  interaction_trace("QUALITY_REQUEST", "quality=%d ms=%.1f", int(quality), interaction_trace_now() - trace_begin);
  return success();
}
EvaluationResult EvaluationCommands::evaluate_final_for_export(
    std::uint64_t exact_document_generation) {
  if (exact_document_generation != editor_.session_.document.mutation_revision()) {
    return {&editor_.evaluation_.evaluator().scene(), std::nullopt,
        EvaluationWarning{std::nullopt,
            "export generation was superseded before Final evaluation", false}, {}};
  }
  if (editor_.tools_.effect_compare) editor_.effects.clear_effect_compare_preview();
  editor_.evaluation_.set_quality(EvaluationQuality::final);
  EvaluationResult result;
  editor_.evaluation_.run([&](RectangleEvaluator& evaluator) {
    const CmykConversionScope cmyk(editor_.session_.document);
    evaluator.set_canvas_isolation({});  // Export the document, independently of canvas isolation.
    result = evaluator.evaluate_frame(
        editor_.session_.document, static_cast<double>(editor_.timeline_.current_frame), editor_.session_.active_artboard_id);
    return result.warning;
  }, false);
  if (!result.scene || result.scene->quality != EvaluationQuality::final) {
    result.warning = EvaluationWarning{std::nullopt,
        "Final export evaluation did not publish the exact requested generation", false};
  }
  return result;
}

}  // namespace vecto::core
