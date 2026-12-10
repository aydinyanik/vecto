#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/property_address_remap.hpp"
#include "vecto/core/field_layers.hpp"
#include "copied_graph_references.hpp"
#include <unordered_set>

namespace vecto::core {
bool Document::retarget_preset_references(const PresetPlacement& preset,
    const std::unordered_map<std::string, Uuid>& replacements) {
  const auto mapped = [&](const Uuid& id) {
    const auto found = replacements.find(id.text()); return found == replacements.end() ? id : found->second;
  };
  const auto optional = [&](std::optional<Uuid>& id) { if (id) *id = mapped(*id); };
  std::unordered_set<Uuid> scope(preset.members.begin(), preset.members.end()), graphs, styles;
  for (const auto& slot : preset.inputs) for (const auto& attachment : slot.attachments) {
    graphs.insert(attachment.graphs.begin(), attachment.graphs.end());
    for (const auto& id : attachment.style_tags)
      if (const auto* tag = appearance.find_style_tag(id)) styles.insert(tag->definition);
  }
  for (const auto& id : visible_order()) {
    const bool member = scope.contains(id);
    if (auto* object = mutable_object_of(id)) {
      for (auto& graph : object->node_graphs) if (member || graphs.contains(graph.id)) {
        std::vector<NodeGraphTag> selected{graph};
        remap_copied_graph_references(selected, mapped, {}, {});
        for (auto& node : selected.front().nodes) {
          node.scope = remap_property_address(std::move(node.scope), replacements);
          for (auto* addresses : {&node.input_properties, &node.input_outputs})
            for (auto& address : *addresses) address = remap_property_address(std::move(address), replacements);
        }
        graph = std::move(selected.front());
      }
    }
    if (!member) continue;
    if (auto* object = mutable_find<InstanceIntent>(id)) object->source = mapped(object->source);
    if (auto* object = mutable_find<ImageIntent>(id))
      for (auto& probe : object->audio_probes) { optional(probe.curve); optional(probe.beat_source); }
    if (auto* object = mutable_find<TextIntent>(id)) {
      if (object->path_binding) object->path_binding->path = mapped(object->path_binding->path);
      for (auto& a : object->effectors) a.effector_id = mapped(a.effector_id);
    }
    if (auto* layers = mutable_field_layers(*this, id)) for (auto& a : *layers) a.field_id = mapped(a.field_id);
    if (auto* object = mutable_find<GenerateModifierIntent>(id)) {
      for (auto* ref : {&object->cloner_area_reference, &object->cloner_path_reference, &object->cloner_point_cloud_reference,
          &object->packing.scale_field, &object->packing.mask_field, &object->halftone.source, &object->halftone.custom_shape,
          &object->circle_packing.target, &object->maze.cutters, &object->maze.solution_source, &object->particles.prototypes,
          &object->puzzle.outline_shape, &object->puzzle.cut_lines, &object->puzzle.tab_profile}) optional(*ref);
      for (auto& emitter : object->particles.emitters) emitter = mapped(emitter);
      for (auto& shape : object->halftone.shapes) shape = mapped(shape);
      for (auto& a : object->cloner_effectors) a.effector_id = mapped(a.effector_id);
      for (auto& binding : object->particles.prototype_bindings) { binding.prototype = mapped(binding.prototype); optional(binding.collision_proxy); }
    }
    if (auto* object = mutable_find<PointGeneratorIntent>(id)) {
      optional(object->cloner_area_reference); optional(object->cloner_path_reference); optional(object->cloner_point_cloud_reference);
      for (auto& a : object->effectors) a.effector_id = mapped(a.effector_id);
    }
    if (auto* object = mutable_find<BendIntent>(id)) {
      optional(object->spline); optional(object->rail); optional(object->slice_extend.cutters); optional(object->fit_curve.boundary);
    }
    if (auto* object = mutable_find<EffectorIntent>(id)) {
      optional(object->target_node_id); optional(object->spline_path_id);
      for (auto& reference : object->text_selections) reference.owner = mapped(reference.owner);
    }
    if (auto* object = mutable_find<FieldIntent>(id)) {
      optional(object->path_reference); optional(object->image_reference); optional(object->point_reference);
      for (auto* values : {&object->object_sources, &object->curvature_sources, &object->curvature_occluders,
                           &object->growth_sources, &object->growth_seeds, &object->growth_bridges})
        for (auto& value : *values) value = mapped(value);
    }
    if (auto* object = mutable_find<BlendIntent>(id)) {
      optional(object->source_a); optional(object->source_b); optional(object->spine);
      for (auto& pair : object->segment_pairs) { pair.source_a = mapped(pair.source_a); pair.source_b = mapped(pair.source_b); }
      for (auto& a : object->effectors) a.effector_id = mapped(a.effector_id);
    }
    if (auto* object = mutable_find<MaskObjectIntent>(id)) { optional(object->source); optional(object->link); }
    if (auto* object = mutable_find<GroupIntent>(id); object && object->dimension)
      for (auto* point : {&object->dimension->start, &object->dimension->end}) point->object = mapped(point->object);
    if (const auto* a = appearance.appearance_of(id)) for (const auto& tag_id : a->style_tags)
      if (const auto* tag = appearance.find_style_tag(tag_id)) styles.insert(tag->definition);
  }
  for (auto& branch : fx_branch_sources_)
    if (styles.contains(branch.definition)) branch.owner = mapped(branch.owner);
  const auto material = [&](auto& entry) {
    optional(entry.material.sdf_source); optional(entry.material.pattern_source);
    optional(entry.material.curvature_source); optional(entry.material.thickness_source);
    for (auto& id : entry.material.curvature_occluders) id = mapped(id);
  };
  for (auto& a : appearances_) if (scope.contains(a.owner)) for (auto& entry : a.base_entries) material(entry);
  for (auto& definition : style_definitions_) if (styles.contains(definition.id)) {
    for (auto& entry : definition.entries) material(entry);
    for (auto& effect : definition.effects) {
      for (auto* ref : {&effect.path_blur_source, &effect.lens_source, &effect.keyer_clean_plate, &effect.keyer_solid_source,
          &effect.keyer_garbage_source, &effect.fx_reference_source, &effect.st_map_source, &effect.texture_source, &effect.focus_blur_source, &effect.surface_source,
          &effect.surface_reflection_source, &effect.light_wrap_source, &effect.light_wrap_point, &effect.tone_matte_source,
          &effect.tone_light_point, &effect.refine_matte_keep, &effect.refine_matte_remove, &effect.speed_lines_center,
          &effect.speed_lines_path, &effect.lens_flare_light, &effect.lens_flare_dirt_image, &effect.vignette_source, &effect.transition_shape_source, &effect.slice_source,
          &effect.coordinate_space_source, &effect.transition_luma_source, &effect.mask_source, &effect.mask_target}) optional(*ref);
      for (auto& occluder : effect.lens_flare_occluders) optional(occluder.object);
      for (auto& element : effect.lens_flare.elements) optional(element.image);
      for (auto& shape : effect.halftone_shapes) shape = mapped(shape);
      for (auto& layer : effect.fields) if (layer.kind == FieldLayerKind::source) layer.field_id = mapped(layer.field_id);
    }
  }
  for (auto& record : custom_properties_)
    for (auto& property : record.properties)
      if (scope.contains(record.owner) || std::ranges::find(preset.controls, property.id) != preset.controls.end())
        for (auto& target : property.media_targets) target = mapped(target);
  for (auto& track : mutable_animation_tracks()) if (scope.contains(track.owner) || styles.contains(track.owner)) {
    if (reference_animation_type(track.value_type)) for (auto& key : track.keys)
      if (auto* value = std::get_if<std::string>(&key.value); value && !value->empty()) *value = mapped(Uuid{*value}).text();
  }
  mark_changed(preset.members, true);
  return finite();
}
}
