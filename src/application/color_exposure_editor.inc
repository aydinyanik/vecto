// Included by animation_editor.cpp. Stage every target before publishing once,
// using existing document color setters and typed Color key validation.
namespace {
bool set_exposure_base(Document& document, const AnimationPropertyAddress& requested, Color color,
                       bool check_rendering_colors = true) {
  if (auto* layer = mutable_field_layer_for_property(document, requested.owner, requested.property))
    return set_field_layer_property(*layer, requested.property, color);
  // 3D particle colors (Color, Color over Life and Color along Trail stops) write
  // through their registered authored property.
  if(requested.property.starts_with("particles3d.") || requested.property.starts_with("surface_material.")) {
    const auto binding=bind_authored_property(requested.property);
    return binding && assign_bound(binding,document,requested.owner,color);
  }
  // Owner-store colors (including glTF reference colors) write through their
  // descriptor; transported colors (and their keyed channels) stay inside the 3D
  // rendering space. `document` is the caller's candidate, discarded on failure.
  if (solid_property(requested.property) || plane_property(requested.property) ||
      area_light_property(requested.property) || requested.property.starts_with("gltf.")) {
    const auto binding = bind_authored_property(requested.property);
    return binding && rendering_color_accepted(document, requested.property, color) &&
           assign_bound(binding, document, requested.owner, color) &&
           (!check_rendering_colors || rendering_colors_fit(document, requested.owner, requested.property));
  }
  if (requested.property == kSwatchColorProperty && document.swatches.find_swatch(requested.owner))
    return document.swatches.set_swatch_color(requested.owner, color);
  if (const auto* swatch = document.swatches.find_swatch(requested.owner);
      swatch && requested.property.starts_with(kSwatchStopPrefix)) {  // SWATCH-002 stop color.
    auto stops = swatch->stops;
    for (auto& stop : stops)
      if (requested.property == swatch_stop_property(stop.id, "color")) {
        stop.color = color;
        return document.swatches.set_swatch_stops(requested.owner, std::move(stops));
      }
    return false;
  }
  // Resolve base aliases in place: this frame is large, so it must not recurse.
  auto address = requested;
  if (address.property == kBaseFillColor || address.property == kBaseStrokeColor) {
    const auto* appearance = document.appearance.appearance_of(address.owner);
    if (!appearance) return false;
    const auto kind = address.property == kBaseFillColor ? AppearanceEntryKind::fill : AppearanceEntryKind::stroke;
    const auto entry = std::ranges::find(appearance->base_entries, kind, &AppearanceEntry::kind);
    if (entry == appearance->base_entries.end()) return false;
    address.property = appearance_color_animation_property(entry->id);
  }
  const auto target = appearance_property_target(document, address.owner, address.property);
  if (const auto* entries = document.appearance.appearance_entries(target)) {
    for (const auto& entry : *entries) {
      const AppearanceEntrySelection selection{target, entry.id};
      if (address.property == appearance_color_animation_property(entry.id) ||
          (address.property == kBaseFillColor && entry.kind == AppearanceEntryKind::fill) ||
          (address.property == kBaseStrokeColor && entry.kind == AppearanceEntryKind::stroke))
        return document.appearance.set_appearance_properties({selection}, {.color = color});
      for (const auto& stop : entry.material.stops)
        if (address.property == gradient_stop_animation_property(entry.id, stop.id, "color"))
          return document.appearance.set_gradient_stop_color(selection, stop.id, color);
      for (const auto& point : entry.material.freeform_points)
        if (address.property == freeform_point_animation_property(entry.id, point.id, "color")) {
          auto points = entry.material.freeform_points;
          std::ranges::find(points, point.id, &FreeformGradientPoint::id)->color = color;
          return document.appearance.set_freeform_gradient_points(selection, points);
        }
      if (entry.path_length_material) for (const auto& stop : entry.path_length_material->stops)
        if (address.property == gradient_stop_animation_property(entry.id, stop.id, "color", true))
          return document.appearance.set_path_gradient_stop_colors({{selection, stop.id}}, color);
    }
  }
  auto field = std::string_view(address.property);
  if (const auto* effect = effect_animation_target(document, address.owner, field)) {
    if (field.starts_with("spectral_refraction.light."))
      return set_spectral_refraction_color_base(document, {address.owner, effect->id}, field, color);
    if (field.starts_with("delta_keyer.")) {
      DeltaKeyerPatch patch;
      if (field=="delta_keyer.screen_color") patch.screen_color=color;
      else if (field=="delta_keyer.key_reference") patch.key_reference=color;
      else if (field=="delta_keyer.spill_reference") patch.spill_reference=color;
      else if (field=="delta_keyer.edge_color") patch.edge_color=color;
      else return false;
      return document.effects.set_effect_properties({{address.owner,effect->id}},{.delta_keyer=patch});
    }
    if (field == "unmultiply_color")
      return document.effects.set_effect_properties({{address.owner, effect->id}}, {.unmultiply_color = color});
    if (field == "overlay_color")
      return document.effects.set_effect_properties({{address.owner, effect->id}}, {.overlay_color = color});
    if (effect->type == EffectType::threshold) {
      EffectProperties properties; properties.threshold.emplace();
      if (field == "threshold.low_color") properties.threshold->low_color = color;
      else if (field == "threshold.high_color") properties.threshold->high_color = color;
      else return false;
      return document.effects.set_effect_properties({{address.owner, effect->id}}, properties);
    }
    if (effect->type == EffectType::tone) {
      for (const auto& slot : tone_color_slots()) if (field == slot.id) {
        EffectProperties properties; properties.tone.emplace().*slot.patch = color;
        return document.effects.set_effect_properties({{address.owner, effect->id}}, properties);
      }
      return false;
    }
    // FX ramp stops: Gradient Map, Noise Texture and Contour Lines.
    const bool contour = effect->type == EffectType::contour_lines;
    for (const auto& stop : contour ? effect->contour.stops : effect->noise_texture.stops)
      if (field == noise_texture_stop_field(stop.id, "color")) {
        EffectProperties properties;
        (contour ? properties.contour_stop : properties.texture_stop) =
            NoiseTextureStopProperties{.stop = stop.id, .offset = std::nullopt, .color = color,
                                       .interpolation = std::nullopt, .midpoint = std::nullopt};
        return document.effects.set_effect_properties({{address.owner, effect->id}}, properties);
      }
    if (effect->type == EffectType::lens_flare) {
      EffectProperties properties;
      if (field == "lens_flare.light_color") {
        properties.lens_flare.emplace().light_color = color;
        return document.effects.set_effect_properties({{address.owner, effect->id}}, properties);
      }
      if (const auto group_address = parse_lens_flare_group_field(field)) {
        if (group_address->field != "tint") return false;
        auto& patch = properties.lens_flare_group.emplace();
        patch.source_effect = effect->id;
        patch.group = group_address->group;
        patch.tint = color;
        return document.effects.set_effect_properties({{address.owner, effect->id}}, properties);
      }
      const auto element_address = parse_lens_flare_element_field(field);
      if (!element_address || element_address->field != "color") return false;
      const auto element = std::ranges::find(effect->lens_flare.elements, element_address->element, &LensFlareElement::id);
      if (element == effect->lens_flare.elements.end()) return false;
      auto& patch = properties.lens_flare_element.emplace();
      patch.source_effect = effect->id;
      patch.element = element->id;
      if (!element_address->stop) {
        patch.color = color;
      } else {
        auto ramp = element->ramp;
        const auto stop = std::ranges::find(ramp, *element_address->stop, &GradientStop::id);
        if (stop == ramp.end()) return false;
        stop->color = color;
        patch.ramp = std::move(ramp);
      }
      return document.effects.set_effect_properties({{address.owner, effect->id}}, properties);
    }
    if (effect->type == EffectType::speed_lines) {
      for (const auto& slot : speed_lines_color_slots()) if (field == slot.id) {
        EffectProperties properties; properties.speed_lines.emplace().*slot.patch = color;
        return document.effects.set_effect_properties({{address.owner, effect->id}}, properties);
      }
      return false;
    }
    if (field == "vignette.color") {
      EffectProperties properties; properties.vignette.emplace().color = color;
      return document.effects.set_effect_properties({{address.owner, effect->id}}, properties);
    }
    if (field == "ink_lines.color") {
      EffectProperties properties; properties.ink_lines.emplace().color = color;
      return document.effects.set_effect_properties({{address.owner, effect->id}}, properties);
    }
    if (field == "light_wrap.tint") {
      EffectProperties properties; properties.light_wrap.emplace().tint = color;
      return document.effects.set_effect_properties({{address.owner, effect->id}}, properties);
    }
    if (field == "color_replace.source_color")
      return document.effects.set_effect_properties({{address.owner, effect->id}}, {.color_replace = ColorReplacePatch{
          .source_color = color, .target_color = {}, .tolerance = {}, .softness = {}, .preserve_shading = {}}});
    if (field == "color_replace.target_color")
      return document.effects.set_effect_properties({{address.owner, effect->id}}, {.color_replace = ColorReplacePatch{
          .source_color = {}, .target_color = color, .tolerance = {}, .softness = {}, .preserve_shading = {}}});
    if (field == "shadow_color")
      return document.effects.set_effect_properties({{address.owner, effect->id}}, {.shadow_color = color});
    if (effect->type == EffectType::color_palette) {
      // One shared patch keeps the debug frame bounded across all palette slots.
      PalettePatch patch;
      bool matched = false;
#define PALETTE_COLOR(INDEX, DEFAULT) \
      if (!matched && field == "palette.color" #INDEX) { patch.color##INDEX = color; matched = true; }
#include "vecto/core/palette_color_fields.inc"
#undef PALETTE_COLOR
      if (matched) return document.effects.set_effect_properties({{address.owner, effect->id}}, {.palette = patch});
    }
  }
  if (const auto* source = document.find_generate_modifier(address.owner)) {
    auto replacement = *source;
    if (address.property == kGeneratePrimaryColor) replacement.primary_fill.color = color;
    else if (address.property == kGenerateSecondaryColor) replacement.secondary_fill.color = color;
    else if (address.property == kGenerateTertiaryColor) replacement.tertiary_fill.color = color;
    else if (address.property == "cloner.transform.color") replacement.cloner_color = color;
    else if (address.property == "particle.color" && source->kind == GenerateModifierKind::particle_system) replacement.particles.color = color;
    else if (address.property == "speed_lines.color" && source->kind == GenerateModifierKind::speed_lines) replacement.speed_lines.lines.color = color;
    else if (address.property == "speed_lines.paper_color" && source->kind == GenerateModifierKind::speed_lines)
      replacement.speed_lines.lines.paper_color = color;
    else if (address.property == "speed_lines.end_color" && source->kind == GenerateModifierKind::speed_lines)
      replacement.speed_lines.lines.end_color = color;
    else return false;
    return document.replace_generate_modifier(address.owner, std::move(replacement));
  }
  if (const auto* source = document.find_point_generator(address.owner)) {
    auto replacement = *source;
    if (address.property == "point_generator.display_color") replacement.display_color = color;
    else if (address.property == "cloner.transform.color") replacement.cloner_color = color;
    else return false;
    return document.replace_point_generator(address.owner, std::move(replacement));
  }
  if (const auto* source = document.find_point_cloud(address.owner);
      source && address.property == "point_cloud.display_color") {
    auto replacement = *source;
    replacement.display_color = color;
    return document.replace_point_cloud(address.owner, std::move(replacement));
  }
  if (const auto* source = document.find_effector(address.owner);
      source && source->kind == EffectorKind::text && valid_text_effector_value(address.property, color)) {
    auto replacement = *source;
    replacement.text_outputs[address.property] = color;
    return document.replace_effector(address.owner, std::move(replacement));
  }
  // Every other registered color writes through its descriptor, so a color
  // property registered with a writer is editable from the shared picker
  // (Indexed Color entries, Live Fill colors) without a branch here.
  const auto binding = bind_authored_property(requested.property);
  return binding && binding.property->write && assign_bound(binding, document, requested.owner, color);
}
#include "color_component_editor.inc"
std::vector<Uuid> color_value_owners(const std::vector<AnimationSample>& values) {
  std::vector<Uuid> owners;
  for (const auto& value : values)
    if (std::ranges::find(owners, value.owner) == owners.end()) owners.push_back(value.owner);
  return owners;
}
} // namespace

} // namespace vecto::core
namespace vecto::application {
core::ActionResult stage_authored_color_edit(core::Document& candidate,const core::AnimationPropertyAddress& address,
    core::Color current,core::Color next,bool auto_key,double frame,core::AnimationInterpolation interpolation) {
  using namespace core;
  if(!animation_component_editable(candidate,address) || !valid_color(next))return {false,"Invalid or locked gradient color"};
  if(const auto staged=stage_color_component_edit(candidate,address,current,next,{},auto_key,frame,interpolation,candidate,{}))return *staged;
  if(current==next)return {true,{}};
  const auto* track=candidate.find_container_animation_track(address.owner,address.property);
  const bool keyed=track?track->enabled:auto_key;
  const bool ok=keyed?candidate.upsert_animation_key(address.owner,address.property,frame,next,interpolation).has_value()
                     :set_exposure_base(candidate,address,next);
  return {ok,ok?"":"Gradient color edit rejected"};
}
}
namespace vecto::core {
ActionResult ColorCommands::stream_color_exposure(const Document& source,
    const std::vector<AnimationSample>& starts, double stops) {
  if (!editor_.session_.transaction || starts.empty() || source.id() != editor_.session_.document.id())
    return failure("Color exposure requires an active color edit");
  auto values = starts;
  for (auto& value : values) {
    const auto* color = std::get_if<Color>(&value.value);
    const auto next = color ? exposed_color(*color, stops) : std::nullopt;
    if (!next) return failure("Color exposure exceeds the finite F16 working range (65504)");
    value.value = *next;
  }
  // Preserve provisional key IDs throughout a scrub. Returning to zero restores
  // the exact start, including removal of keys first created by this gesture.
  return edit_color_values(values, "Color Exposure", stops == 0.0 ? &source : nullptr);
}

ActionResult ColorCommands::edit_color_values(const std::vector<AnimationSample>& requested, std::string label,
    const Document* source, std::optional<std::pair<ColorAnimationComponent, double>> component,
    const Document* component_source, std::span<const ColorComponentHueHint> powerless_hues) {
  if (!editor_.session_.document_open || requested.empty()) return failure("Select an editable color first");
  for (const auto& sample : requested)
    if (auto refusal = selected_layer_channel_refusal(editor_.session_.document, sample.owner, sample.property); !refusal.empty())
      return failure(std::move(refusal));
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional{editor_.snapshot()};
  // A selected Instance's colors edit its localized values (INSTANCE-002).
  if (!editor_.view_scratch_edit_ && std::ranges::any_of(requested, [&](const AnimationSample& sample) {
        return editor_.view_target(sample.owner);
      })) {
    auto result = editor_.edit_view_nodes([&](const Uuid&) {
      return edit_color_values(requested, label, source, component, component_source, powerless_hues);
    });
    if (result.ok && before && !(before->document == editor_.session_.document)) editor_.push_history(std::move(label), *before);
    return result;
  }
  // Linked fields edit their swatch; mixed or forced-local edits unlink first.
  auto route = route_swatch_color_edit(source ? *source : editor_.session_.document, requested,
      editor_.session_.swatch_force_local, powerless_hues);
  const auto& values = route.values;
  const Document& state = route.unlinked ? *route.unlinked : editor_.session_.document;
  for (const auto& start : values) {
    const auto* color = std::get_if<Color>(&start.value);
    if (!color || !valid_color(*color)) return failure("Color must be finite with valid coverage alpha");
    const AnimationPropertyAddress address{start.owner, start.property};
    const auto type = animatable_property_type(state, start.owner, start.property);
    if (type != AnimationValueType::color || !animation_component_editable(state, address))
      return failure("Color target is missing, unsupported or locked");
  }
  // The optional gesture snapshot is used only for exact neutral restoration.
  Document candidate = route.unlinked ? std::move(*route.unlinked) : source ? *source : editor_.session_.document;
  // The displayed colors an edit starts from: a component edit keeps their other components.
  const auto displayed_owners = [&](const Document&) { return color_value_owners(values); };
  const DisplayedOwnerInputs displayed{editor_, displayed_owners};
  std::vector<Uuid> owners;
  for (std::size_t i = 0; i < values.size(); ++i) {
    const auto& start = values[i];
    const auto color = std::get<Color>(start.value);
    const AnimationPropertyAddress address{start.owner, start.property};
    const auto* track = candidate.find_container_animation_track(start.owner, start.property);
    auto current = application::color_edit_value(source ? *source : displayed.get(), address);
    if (std::ranges::find(owners, start.owner) == owners.end()) owners.push_back(start.owner);
    if (source) continue; // The neutral exposure gesture restores its exact snapshot.
    if (current) if (const auto staged = stage_color_component_edit(candidate, address, *current,
        color, component, editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation,
        component_source ? *component_source : candidate,
        route.powerless_hues.empty() ? std::nullopt : route.powerless_hues[i])) {
      if (!staged->ok) return *staged;
      continue;
    }
    if (current && *current == color) continue;
    const bool keyed = animatable_property_type(candidate, start.owner, start.property) &&
        (track ? track->enabled : editor_.timeline_.auto_key);
    if (keyed) {
      if (!candidate.upsert_animation_key(start.owner, start.property, editor_.timeline_.current_frame, color,
                                           editor_.timeline_.default_interpolation))
        return failure("Color key rejected atomically");
    } else if (!set_exposure_base(candidate, address, color)) {
      const auto base = application::color_edit_value(candidate, address);
      if (!base || *base != color) return failure("Color edit rejected atomically");
    }
  }
  if (candidate == editor_.session_.document) return success();
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  if (editor_.session_.transaction) editor_.session_.transaction->position_feedback_excluded = true;
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  if (before) editor_.push_history(std::move(label), *before);
  editor_.evaluate();
  editor_.swatches.note_recent_colors(values);
  return success();
}

ActionResult ColorCommands::edit_color_component(const std::vector<AnimationPropertyAddress>& colors,
    ColorAnimationComponent component, double value, const Document* component_source,
    std::span<const ColorComponentHueHint> powerless_hues) {
  if (!valid_color_component_value(component, value)) return failure("Invalid color component value");
  if (component_source && (!editor_.session_.transaction || component_source->id() != editor_.session_.document.id()))
    return failure("A relative color edit requires the active document's gesture source");
  std::vector<AnimationSample> values;
  std::vector<ColorComponentHueHint> value_hints;
  const auto displayed_owners = [&](const Document&) {
    std::vector<Uuid> owners;
    for (const auto& requested : colors) {
      const auto owner = linked_gradient_stop_address(editor_.session_.document, requested).value_or(requested).owner;
      if (std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
    }
    return owners;
  };
  const DisplayedOwnerInputs displayed{editor_, displayed_owners};
  for (const auto& requested : colors) {
    // Stops of a gradient-linked field edit the gradient swatch's stops.
    const auto address = linked_gradient_stop_address(editor_.session_.document, requested).value_or(requested);
    if (std::ranges::any_of(values, [&](const auto& item) {
          return item.owner == address.owner && item.property == address.property;
        })) continue;
    const auto color = application::color_edit_value(displayed.get(), address);
    if (!color) return failure("Color target is missing");
    values.push_back({{}, address.owner, address.property, color_with_component(*color, component, value)});
    if (const auto hint = std::ranges::find(powerless_hues, requested, &ColorComponentHueHint::color);
        hint != powerless_hues.end()) value_hints.push_back({address, hint->hue});
  }
  return edit_color_values(values, "Edit Color Component", nullptr, std::pair{component, value}, component_source, value_hints);
}

std::optional<ActionResult> ColorCommands::edit_color_properties(
    const std::vector<PropertyEdit>& edits, std::string label, const std::vector<Uuid>* explicit_targets) {
  if (editor_.session_.text_edit || edits.empty() || !std::ranges::all_of(edits, [](const auto& edit) {
        return std::holds_alternative<Color>(edit.value);
      })) return std::nullopt;
  std::vector<AnimationSample> values;
  for (const auto& edit : edits) {
    const auto targets = editor_.eligible_targets(edit.id, explicit_targets ? *explicit_targets
        : editor_.session_.transaction ? editor_.session_.transaction->captured_targets : editor_.session_.selection.ordered);
    if (targets.empty()) return failure("No eligible color targets");
    for (const auto& target : targets) values.push_back({{}, target, edit.id, std::get<Color>(edit.value)});
  }
  return edit_color_values(values, std::move(label));
}
