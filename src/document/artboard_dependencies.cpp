#include "vecto/core/artboard_dependencies.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/surface_material.hpp"

#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
std::unordered_set<Uuid> artboard_dependencies(const Document& document, const Uuid& root,
    bool include_compositions) {
  std::unordered_set<Uuid> boards{root}, visited;
  // The result holds only artboard ids, so a sole root artboard is its own
  // closure; skip the whole-document walk that would run on every edit.
  if (document.artboards().size() == 1 && document.artboards().front().id == root) return boards;
  const auto visit = [&](auto&& self, const core::Uuid& id, const ArtboardIntent* owner = nullptr) -> void {
    if (!visited.insert(id).second) return;
    if (const auto* source = document.find_fx_branch_source(id)) { self(self,source->owner); return; }
    const auto* board = document.find_artboard(id);
    // Board children and descendants share the known owner; avoid a linear owner scan per node.
    if (!board) board = owner ? owner : document.owning_artboard(id);
    if (board && boards.insert(board->id).second) for (const auto& child : board->children) self(self,child,board);
    if (document.find_artboard(id)) for (const auto& child : board->children) self(self,child,board);
    const auto ref = [&](const std::optional<core::Uuid>& value) { if(value)self(self,*value); };
    if (const auto* layer = document.layers_3d.find(id)) ref(layer->environment_image);
    if(const auto* fluid=document.physics.fluid(id))ref(fluid->source);
    const auto fields = [&](const auto& values) { for(const auto& value:values)self(self,value.field_id); };
    const auto effectors = [&](const auto* value) { if(value)for(const auto& entry:value->effectors)self(self,entry.effector_id); };
    if(const auto* instance=document.find_instance(id))self(self,instance->source);
    if(const auto* group=document.find_group(id)){if(include_compositions&&group->composition)self(self,group->composition->source);fields(group->layout_fields);}
    if(const auto* bend=document.find_bend(id))fields(bend->field_assignments);
    if(const auto* primitive=document.find_primitive(id))fields(primitive->field_assignments);
    if(const auto* text=document.find_text(id))fields(text->field_assignments);
    if(const auto* image=document.raster.find_image(id))fields(image->field_assignments);
    if(const auto* effector=document.find_effector(id)) {
      fields(effector->fields);
      ref(effector->target_node_id);
      ref(effector->spline_path_id);
    }
    if (const auto* field = document.find_field(id)) {
      fields(field->fields);
      ref(field->point_reference);
      ref(field->image_reference);
      ref(field->path_reference);
      for (const auto& source : field->object_sources) self(self, source);
      for (const auto& source : field->curvature_sources) self(self, source);
      for (const auto& source : field->curvature_occluders) self(self, source);
      for (const auto& source : field->growth_sources) self(self, source);
      for (const auto& source : field->growth_seeds) self(self, source);
      for (const auto& source : field->growth_bridges) self(self, source);
    }
    if(const auto* text=document.find_text(id)){effectors(text);if(text->path_binding)self(self,text->path_binding->path);}
    effectors(document.find_blend(id));effectors(document.find_point_cloud(id));effectors(document.find_point_generator(id));
    const core::PointGenerationIntent* points=document.find_point_generator(id);
    if(const auto* generator=document.find_generate_modifier(id)) {
      points=generator;fields(generator->field_assignments);
      for (const auto& assignment : generator->cloner_effectors) self(self, assignment.effector_id);
      ref(generator->halftone.source);ref(generator->halftone.custom_shape);ref(generator->circle_packing.target);
      for (const auto& shape : generator->halftone.shapes) self(self, shape);
      ref(generator->maze.cutters);ref(generator->maze.solution_source);
      ref(generator->puzzle.outline_shape);ref(generator->puzzle.cut_lines);ref(generator->puzzle.tab_profile);
      for (const auto& source : generator->particles.emitters) self(self, source);
      ref(generator->particles.prototypes);
      for (const auto& binding : generator->particles.prototype_bindings) ref(binding.collision_proxy);
    }
    if(points){ref(points->cloner_area_reference);ref(points->cloner_path_reference);ref(points->cloner_point_cloud_reference);}
    if(const auto* object=document.object_of(id))for(const auto& graph:object->node_graphs)for(const auto& node:graph.nodes)
      if(node.reference.absolute)self(self,node.reference.target);
    // A mesh whose material tag links a Material object draws that Material's channels
    // (procedural-materials.md 9), so the Material's board is evaluated with it.
    // A document Material's artwork textures (its graph's texture nodes, shader-graph.md 5.5)
    // are evaluated with the mesh too.
    for(const auto& tag:document.surface_materials.all().tags) {
      if(tag.owner!=id)continue;
      if(const auto* graph=document.surface_materials.graph(tag.material))
        for(const auto& node:graph->nodes) {
          if(node.texture_source.kind!=GraphTextureSourceKind::none && node.texture_source.kind!=GraphTextureSourceKind::image &&
             node.texture_source.kind!=GraphTextureSourceKind::imported)
            self(self,node.texture_source.target);
          // A Sample Field node's Field (shader-graph.md 5.6), on whatever artboard it sits.
          // A Camera Projection's camera (5.5) likewise.
          if((node.kind==PropertyGraphNodeKind::sample_field ||
              node.kind==PropertyGraphNodeKind::shader_camera_projection) && node.reference.absolute)
            self(self,node.reference.target);
        }
    }
    if(const auto* appearance=document.appearance.appearance_of(id)) {
      for(const auto& entry:appearance->base_entries){ref(entry.material.sdf_source);ref(entry.material.pattern_source);ref(entry.material.curvature_source);ref(entry.material.thickness_source);for(const auto& occluder:entry.material.curvature_occluders)self(self,occluder);}
      for(const auto& tag_id:appearance->style_tags)if(const auto* tag=document.appearance.find_style_tag(tag_id)) {
        self(self,tag_id);self(self,tag->definition);
        if(const auto* style=document.appearance.find_style_definition(tag->definition)) {
          for(const auto& entry:style->entries){ref(entry.material.sdf_source);ref(entry.material.pattern_source);ref(entry.material.curvature_source);ref(entry.material.thickness_source);for(const auto& occluder:entry.material.curvature_occluders)self(self,occluder);}
          for (const auto& effect : style->effects) {
            ref(effect.mask_source);
            ref(effect.path_blur_source);
            ref(effect.lens_source);
            ref(effect.fx_reference_source);
            ref(effect.st_map_source);
            ref(effect.texture_source);
            ref(effect.focus_blur_source);
            ref(effect.surface_source);
            ref(effect.surface_reflection_source);
            ref(effect.light_wrap_source);
            ref(effect.light_wrap_point);
            ref(effect.speed_lines_center);
            ref(effect.speed_lines_path);
            for (const auto& shape : effect.halftone_shapes) ref(shape);
            ref(effect.lens_flare_light);
            for (const auto& occluder : effect.lens_flare_occluders) ref(occluder.object);
            for (const auto& element : effect.lens_flare.elements) ref(element.image);
            ref(effect.lens_flare_dirt_image);
            ref(effect.vignette_source);
            ref(effect.tone_matte_source);
            ref(effect.tone_light_point);
            ref(effect.refine_matte_keep);
            ref(effect.refine_matte_remove);
            ref(effect.keyer_clean_plate);
            ref(effect.keyer_solid_source);
            ref(effect.keyer_garbage_source);
            ref(effect.slice_source);
            ref(effect.coordinate_space_source);
            ref(effect.transition_shape_source);
            ref(effect.transition_luma_source);
          }
        }
      }
    }
    for (const auto& track : document.composed_read_animation_tracks())
      if (track.owner == id &&
          (track.value_type == AnimationValueType::reference ||
           track.value_type == AnimationValueType::optional_reference))
      for(const auto& key:track.keys)if(const auto* value=std::get_if<std::string>(&key.value);value&&!value->empty())self(self,core::Uuid{*value});
    if(const auto* children=document.children_of(id))for(const auto& child:*children)self(self,child,board);
  };
  visit(visit,root);return boards;
}
bool artboard_scope_includes(const Document& document, const std::unordered_set<Uuid>& boards, const Uuid& owner) {
  if (boards.contains(owner)) return true;
  return std::ranges::any_of(animation_affected_owners(document, owner), [&](const Uuid& affected) {
    const auto* board = document.owning_artboard(affected);
    return board && boards.contains(board->id);
  });
}
}
