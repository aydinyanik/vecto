#include "dependency_index.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/modifier_input.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/surface_material.hpp"

#include <algorithm>
#include <concepts>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

using Targets = std::vector<Uuid>;

void add(Targets& out, const Uuid& id) {
  if (!id.empty() && std::ranges::find(out, id) == out.end()) out.push_back(id);
}
void add(Targets& out, const std::optional<Uuid>& id) {
  if (id) add(out, *id);
}
void add_fields(Targets& out, std::span<const FieldAssignment> fields) {
  for (const auto& field : fields) add(out, field.field_id);
}
void add_effectors(Targets& out, std::span<const EffectorAssignment> effectors) {
  for (const auto& effector : effectors) add(out, effector.effector_id);
}

// Whether an Emitter or Group of 3D Particle System `system` lights its particles (particles-3d.md
// 8.6): Light Response above 0% or animated.
bool lit_particle_system(const Document& doc, const Uuid& system) {
  for (const auto& group : doc.groups()) {
    if (!group.particles_3d || !particle_3d_has_appearance(group.particles_3d->role)) continue;
    const auto* track = doc.find_raw_only_animation_track(group.id, "particles3d.light_response");
    if (!(group.particles_3d->light_response > 0) && !(track && track->enabled)) continue;
    for (auto at = doc.parent_of(group.id); at; at = doc.parent_of(*at))
      if (*at == system) return true;
  }
  return false;
}

// A lit body reads its 3D Layer's Area Lights and Shadow Catchers, and the layer's environment.
void add_layer_lighting(const Document& doc, const Uuid& member, Targets& out) {
  for (const auto& light : layer_3d_light_owners(doc, member)) add(out, light);
  if (const auto layer = layer_3d_enclosing(doc, member)) add(out, *layer);
}

// What the Material tags on `surface` and its ancestors read: their Fields, the linked
// Materials' texture sources and linked Material objects. Every potential assignment
// counts, even a disabled tag: enabling a tag is sampled state, whereas changing its
// resource link is structural. Returns whether any tag applies.
bool add_material_tags(const Document& document, const Uuid& surface, Targets& out) {
  bool tagged = false;
  for (std::optional<Uuid> owner{surface}; owner; owner = document.parent_of(*owner))
    for (const auto& tag : document.surface_materials.all().tags) {
      if (tag.owner != *owner) continue;
      tagged = true;
      add_fields(out, tag.fields);
      // Texture nodes of its graph (shader-graph.md 5.5) read their sources the same way, and
      // Sample Field nodes (5.6) their Fields.
      if (const auto* graph = document.surface_materials.graph(tag.material))
        for (const auto& node : graph->nodes) {
          if (node.texture_source.kind != GraphTextureSourceKind::none) add(out, node.texture_source.target);
          if (node.kind == PropertyGraphNodeKind::sample_field)
            add(out, resolve_graph_reference(document, tag.material, node.reference));
          // A Camera Projection (5.5) reads its camera; unpicked, the artboard's output camera,
          // and the artboard for which camera that is.
          if (node.kind == PropertyGraphNodeKind::shader_camera_projection) {
            const bool picked = node.reference.absolute ? !node.reference.target.empty() : !node.reference.path.empty();
            if (picked) {
              add(out, resolve_graph_reference(document, tag.material, node.reference));
            } else if (const auto* board = document.owning_artboard(surface)) {
              add(out, board->id);
              add(out, board->output_camera);
            }
          }
        }
    }
  return tagged;
}

// The edge declarations. Each lists what a consumer kind reads.

void declare(const Document& doc, const GroupIntent& group, Targets& out) {
  if (group.drawing_sheet) for (const auto& e : group.drawing_sheet->exposures)
    if (e.tween && !e.tween->easing_layer.text().empty() && e.tween->easing_layer != group.id) add(out, e.tween->easing_layer);
  if(group.particles_3d && group.particles_3d->role==Particle3DRole::system) {
    const auto* board=doc.owning_artboard(group.id);
    if(board) {
      add(out,board->id);
      // Membership is edited on the Force, so even an untargeted Force is an
      // input to eligibility. Parent transforms propagate through this edge.
      for(const auto& force:doc.physics.physics_forces())
        if(doc.owning_artboard(force.id)==board)add(out,force.id);
    }
    // Lit, or casting into its 3D Layer's shadow grid (8.6): the layer's lights and settings.
    if(lit_particle_system(doc,group.id) || layer_3d_enclosing(doc,group.id))add_layer_lighting(doc,group.id,out);
  }
  // A Shape Particles emitter reads its spawn Condition, which nests no operators.
  if (group.particles_3d && !group.particles_3d->condition.empty()) add(out, group.particles_3d->condition);
  // An Image emitter reads its picked image or paint layer, with its placement (4.2).
  if (group.particles_3d && !group.particles_3d->source.empty())
    for (std::optional<Uuid> at{group.particles_3d->source}; at; at = doc.parent_of(*at)) if (*at != group.id) add(out, *at);
  // Avoid, Follow Surface and Form operators read the objects they list, with their placement (7.4).
  if (group.particles_3d)
    for (const auto* objects : {&group.particles_3d->avoid_objects, &group.particles_3d->surface_objects, &group.particles_3d->form_objects})
      for (const auto& object : *objects)
        for (std::optional<Uuid> at{object}; at; at = doc.parent_of(*at)) if (*at != group.id) add(out, *at);
  if (group.selection_object) for (const auto& member : resolve_selection_object(doc, group.id).roots) add(out, member);
  if (group.dimension) for (const auto& source : {group.dimension->start.object, group.dimension->end.object}) {
    for (std::optional<Uuid> at{source}; at; at = doc.parent_of(*at)) if (*at != group.id) add(out, *at);
    if (const auto* board = doc.owning_artboard(source)) for (const auto& root : board->children)
      if (const auto* bend = doc.find_bend(root); bend && bend->children.empty()) { add(out, root); add(out, board->id); }
  }
  if (group.recording) add(out, group.recording->video);
  // A perspective plane maps through its ancestors' transforms.
  if (group.perspective && group.perspective->role == PerspectiveRole::plane) add(out, group.id);
  if (group_owns_fields(group))
    for (const auto& layer : group.layout_fields)
      if (layer.kind == FieldLayerKind::source) add(out, layer.field_id);
  if (group.composition) add(out, group.composition->source);
}

void declare(const Document&, const TextIntent& text, Targets& out) {
  if (text.path_binding) add(out, text.path_binding->path);
  add_effectors(out, text.effectors);
  // A Text Fields list reads its Fields where the Text is (data-sources.md 9.6).
  if (text.field_assignments.empty()) return;
  add(out, text.id);  // follows its ancestors
  add_fields(out, text.field_assignments);
}

void declare(const Document&, const BlendIntent& blend, Targets& out) {
  add(out, blend.spine);
  add_effectors(out, blend.effectors);
}

void declare(const Document&, const BendIntent& bend, Targets& out) {
  add(out, bend.spline);
  add(out, bend.rail);
  if (bend.kind == DeformerKind::slice_extend) add(out, bend.slice_extend.cutters);
  // Bound Bones: their pose, joint shape and solved stretch.
  if (bend.kind == DeformerKind::rig_binding)
    for (const auto& bone : bend.rig_binding.route) add(out, bone.bone);
  if (bend.kind == DeformerKind::fit_curve && bend.fit_curve.boundary) {
    add(out, bend.fit_curve.boundary);
  }
  add_fields(out, bend.field_assignments);
}

void declare(const Document&, const GenerateModifierIntent& generate, Targets& out) {
  using K = GenerateModifierKind;
  if (clones_child_sources(generate.kind) || generate.kind == K::circle_packing) {
    add(out, generate.id);  // a point source follows its ancestors
    add(out, generate.circle_packing.target);
    add(out, generate.cloner_path_reference);
    add(out, generate.cloner_area_reference);
    add(out, generate.cloner_point_cloud_reference);
  }
  if (generate.kind == K::packing) {
    add(out, generate.packing.scale_field);
    add(out, generate.packing.mask_field);
  }
  if (generate.kind == K::halftone) {
    add(out, generate.halftone.source);  // samples its processed appearance
    add(out, generate.halftone.custom_shape);
    for (const auto& shape : generate.halftone.shapes) add(out, shape);
  }
  if (generate.kind == K::maze) add(out, generate.maze.cutters);
  if (generate.kind == K::maze_solution) add(out, generate.maze.solution_source);
  if (generate.kind == K::puzzle) {
    add(out, generate.id);  // Effectors place pieces in world space
    add(out, generate.puzzle.outline_shape);
    add(out, generate.puzzle.cut_lines);
    add(out, generate.puzzle.tab_profile);
  }
  add_effectors(out, generate.cloner_effectors);
  add_fields(out, generate.field_assignments);
}

void declare(const Document&, const EffectorIntent& effector, Targets& out) {
  add(out, effector.target_node_id);
  add(out, effector.spline_path_id);
  add_fields(out, effector.fields);
}

void declare(const Document& document, const FieldIntent& field, Targets& out) {
  add(out, field.id);  // fields sample in world space
  add(out, field.path_reference);
  add(out, field.point_reference);
  // Object Fields read each source's branch (descendants register through ancestry).
  if (field.kind == FieldKind::object) for (const auto& source : field.object_sources) add(out, source);
  if (field.kind == FieldKind::growth)
    for (const auto* list : {&field.growth_sources, &field.growth_seeds, &field.growth_bridges})
      for (const auto& source : *list) add(out, source);
  if (field.kind == FieldKind::curvature) {
    for (const auto& source : field.curvature_sources) add(out, source);
    for (const auto& source : field.curvature_occluders) add(out, source);
  }
  if (field.kind == FieldKind::image || field.kind == FieldKind::color_range || field.kind == FieldKind::optical_flow || field.kind == FieldKind::depth_ai) add(out, field.image_reference);
  // Name rows read the owners of the sets they match now; renames rebuild the index (sync).
  if (field.kind == FieldKind::selection_set)
    for (const auto& set : input_matched_sets(document, field.input, document_selection_sets(document))) add(out, set.owner);
  for (const auto& layer : field.fields)
    if (layer.kind == FieldLayerKind::source) add(out, layer.field_id);
}

void declare_point_source(const Document& document, const PointSourceIntent& source, Targets& out) {
  add(out, source.id);  // a point source follows its ancestors
  add_effectors(out, source.effectors);
  // Childless sibling modifiers in scope (Grid Snap) act on the points. Any
  // kind is declared, so a kind change does not change the edges.
  for (std::optional<Uuid> cursor = source.id; cursor; cursor = document.parent_of(*cursor)) {
    const bool child_scope = *cursor == source.id || document.find_bend(*cursor) ||
        document.find_group(*cursor) || document.find_boolean(*cursor) ||
        document.find_generate_modifier(*cursor) || document.find_blend(*cursor);
    if (!child_scope) continue;
    if (const auto* children = document.children_of(*cursor))
      for (const auto& child : *children)
        if (const auto* modifier = document.find_bend(child); modifier && modifier->children.empty())
          add(out, child);
  }
}

void declare(const Document& document, const PointCloudIntent& cloud, Targets& out) {
  declare_point_source(document, cloud, out);
}

void declare(const Document& document, const PointGeneratorIntent& generator, Targets& out) {
  declare_point_source(document, generator, out);
  add(out, point_generation_reference(generator));
}

void declare(const Document&, const InstanceIntent& instance, Targets& out) {
  add(out, instance.source);
}

// Field-driven shapes read their Fields where the shape is; a 3D primitive reads the
// Material tags it shows.
void declare(const Document& document, const PrimitiveIntent& shape, Targets& out) {
  // Tag edits (Enabled, link) on it or an ancestor re-resolve it: it follows its ancestors.
  if (shape.kind == PrimitiveKind::parametric_3d && add_material_tags(document, shape.id, out)) add(out, shape.id);
  if (shape.field_assignments.empty()) return;
  add(out, shape.id);  // follows its ancestors
  add_fields(out, shape.field_assignments);
}

// A Mask's binding reads its (linked) source, and a link its master's shared settings and Mask FX.
void declare(const Document& document, const MaskObjectIntent& mask, Targets& out) {
  add(out, mask.link);
  add(out, mask_settings_owner(document, mask).source);
}

void declare(const Document& document,const ImageIntent& image,Targets& out) {
  if(image.splat) {
    // A Gaussian Splat frame reads its artboard's output camera, as 3D particle systems do.
    if(const auto* board=document.owning_artboard(image.id))add(out,board->id);
    // A glTF reference's splat object is posed by the reference's scene, clip and timing.
    if(image.splat->gltf_mesh>=0)if(const auto parent=document.parent_of(image.id))
      if(const auto* proxy=document.find_group(*parent);proxy && proxy->gltf_proxy)add(out,proxy->gltf_proxy->reference);
    // A lit capture (gaussian-splats.md sections 6 and 7) reads its 3D Layer's Area Lights and
    // the Shadow Catchers its shadows reach.
    const auto* response=document.find_composed_read_animation_track(image.id,"splat.light_response");
    if(image.splat->light_response>0 || (response && response->enabled))add_layer_lighting(document,image.id,out);
    // Its shadow grid holds every casting capture of the layer (section 7, GS-007).
    if(image.splat->light_response>0 || (response && response->enabled))
      for(const auto& other:layer_3d_splat_owners(document,image.id))add(out,other);
    return;
  }
  // An Image Source Fields list reads its Fields where the image is (data-sources.md 6.4).
  if(!image.field_assignments.empty()) {
    add(out,image.id);  // follows its ancestors
    add_fields(out,image.field_assignments);
  }
  if(!image.gltf)return;
  for(const auto& group:document.groups())if(group.gltf_proxy && group.gltf_proxy->reference==image.id)
    add_material_tags(document,group.id,out);
  if(!image.gltf->native_camera.empty())add(out,Uuid{image.gltf->native_camera});
  if(const auto* track=document.find_composed_read_animation_track(image.id,"gltf.native_camera");track && track->enabled)
    for(const auto& key:track->keys)if(const auto* id=std::get_if<std::string>(&key.value);id && !id->empty())add(out,Uuid{*id});
}

// A Force reads its Field stack, so a Field edit replays the 3D particles the Force drives.
void declare(const Document&, const PhysicsForceIntent& force, Targets& out) {
  add_fields(out, force.fields);
}

// Every enabled reference key, not only the current sample's: histories (Trails, simulations)
// replay earlier frames that read the references keyed there.
void declare_reference_keys(const Document& document, const Uuid& id, Targets& out) {
  // Composed reads include layer and clip tracks; the owner index covers Base tracks only.
  const auto& tracks = document.composed_read_animation_tracks();
  const bool base_only = &tracks == &document.base_animation_tracks();
  const auto declare_track = [&](const AnimationTrack& track) {
    if (!track.enabled || track.owner != id || !reference_animation_type(track.value_type)) return;
    for (const auto& key : track.keys)
      if (const auto* reference = std::get_if<std::string>(&key.value); reference && !reference->empty()) add(out, Uuid{*reference});
  };
  // The owner index, when built, avoids scanning every track for each redeclared node.
  if (const auto positions = base_only ? document.animation_track_positions(id) : std::nullopt) {
    for (const auto position : *positions) declare_track(tracks[position]);
  } else {
    for (const auto& track : tracks) declare_track(track);
  }
}

void declare_node(const Document& document, const Uuid& id, Targets& out) {
  if (const auto* force = document.physics.find_physics_force(id)) declare(document, *force, out);
  if (const auto* group = document.find_group(id)) declare(document, *group, out);
  if (const auto* text = document.find_text(id)) declare(document, *text, out);
  if (const auto* blend = document.find_blend(id)) declare(document, *blend, out);
  if (const auto* bend = document.find_bend(id)) declare(document, *bend, out);
  if (const auto* generate = document.find_generate_modifier(id)) declare(document, *generate, out);
  if (const auto* effector = document.find_effector(id)) declare(document, *effector, out);
  if (const auto* field = document.find_field(id)) declare(document, *field, out);
  if (const auto* cloud = document.find_point_cloud(id)) declare(document, *cloud, out);
  if (const auto* generator = document.find_point_generator(id)) declare(document, *generator, out);
  if (const auto* instance = document.find_instance(id)) declare(document, *instance, out);
  if (const auto* mask = document.masks.find(id)) declare(document, *mask, out);
  if (const auto* primitive = document.find_primitive(id)) declare(document, *primitive, out);
  if (const auto* image = document.raster.find_image(id)) declare(document, *image, out);
  declare_reference_keys(document, id, out);
}

void append(const std::unordered_map<Uuid, std::vector<Uuid>>& edges, const Uuid& key,
            std::vector<Uuid>& out) {
  if (const auto found = edges.find(key); found != edges.end())
    out.insert(out.end(), found->second.begin(), found->second.end());
}

}  // namespace

std::vector<Uuid> node_dependencies(const Document& document, const Uuid& id) {
  Targets targets;
  declare_node(document, id, targets);
  return targets;
}

void DependencyIndex::sync(const Document& document) {
  const auto revision = document.mutation_revision();
  if (!built_ || document_ != document.id() ||
      structural_revision_ != document.structural_revision() || revision < mutation_revision_)
    return rebuild(document);
  if (revision == mutation_revision_) return;
  std::optional<RevisionChanges> gap;
  if (revision != mutation_revision_ + 1 && !(gap = document.changes_since(mutation_revision_)))
    return rebuild(document);
  Targets targets;
  for (const auto& id : gap ? gap->nodes : document.last_changed_nodes()) {
    if (const auto name = names_.find(id); name != names_.end() && name->second != selection_name_signature(document, id))
      return rebuild(document);
    targets.clear();
    declare_node(document, id, targets);
    const auto found = declared_.find(id);
    if (found == declared_.end() ? !targets.empty() : found->second != targets) return rebuild(document);
  }
  mutation_revision_ = revision;
}

void DependencyIndex::rebuild(const Document& document) {
  declared_.clear();
  by_target_.clear();
  by_ancestor_.clear();
  names_.clear();
  if (std::ranges::any_of(document.fields(), [](const FieldIntent& field) {
        return field.kind == FieldKind::selection_set && modifier_input_active(field.input); }))
    for (const auto& id : document_nodes(document)) names_.emplace(id, selection_name_signature(document, id));
  Targets targets;
  const auto declare_all = [&](const auto& intents) {
    for (const auto& intent : intents) {
      targets.clear();
      declare(document, intent, targets);
      if (!targets.empty()) declared_.insert_or_assign(intent.id, targets);
    }
  };
  declare_all(document.groups());
  declare_all(document.texts());
  declare_all(document.blends());
  declare_all(document.bends());
  declare_all(document.generate_modifiers());
  declare_all(document.effectors());
  declare_all(document.fields());
  declare_all(document.point_clouds());
  declare_all(document.point_generators());
  declare_all(document.instances());
  declare_all(document.primitives());
  declare_all(document.raster.images());
  declare_all(document.masks.all());
  declare_all(document.physics.physics_forces());
  // Owners of reference keys declare as sync() redeclares them, with every keyed reference.
  for (const auto& track : document.composed_read_animation_tracks()) {
    if (!track.enabled || !reference_animation_type(track.value_type)) continue;
    targets.clear();
    declare_node(document, track.owner, targets);
    if (!targets.empty()) declared_.insert_or_assign(track.owner, targets);
  }
  for (const auto& [dependent, edges] : declared_)
    for (const auto& target : edges) {
      by_target_[target].push_back(dependent);
      for (auto cursor = document.parent_of(target); cursor; cursor = document.parent_of(*cursor)) {
        auto& dependents = by_ancestor_[*cursor];
        if (dependents.empty() || dependents.back() != dependent) dependents.push_back(dependent);
      }
    }
  document_ = document.id();
  structural_revision_ = document.structural_revision();
  mutation_revision_ = document.mutation_revision();
  built_ = true;
}

void DependencyIndex::collect_dependents(const Document& document, const Uuid& node,
                                         std::vector<Uuid>& out) const {
  append(by_target_, node, out);
  append(by_ancestor_, node, out);
  for (auto cursor = document.parent_of(node); cursor; cursor = document.parent_of(*cursor))
    append(by_target_, *cursor, out);
  // Artboards hold their roots without being their parent.
  if (const auto* board = document.owning_artboard(node); board && board->id != node)
    append(by_target_, board->id, out);
}

bool DependencyIndex::has_dependents(const Document& document, const Uuid& node) const {
  std::vector<Uuid> found;
  collect_dependents(document, node, found);
  return !found.empty();
}

}  // namespace vecto::core
