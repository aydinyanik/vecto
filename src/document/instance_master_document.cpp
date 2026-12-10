#include "vecto/core/document.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/rope.hpp"
#include "layer_3d_document.hpp"

#include <algorithm>

namespace vecto::core {

std::optional<Uuid> Document::make_instance_master(const Uuid& instance_id, std::string* error) {
  if (error) error->clear();
  const auto* selected = find_instance(instance_id);
  if (!selected || find_instance(selected->source) ||
      effective_lock(instance_id, LockScope::hierarchy) ||
      effective_lock(selected->source, LockScope::hierarchy))
    return std::nullopt;

  const auto placement_track = [](const AnimationTrack& track) {
    return track.property.starts_with("transform.");
  };
  // An Instance's lifecycle/reference channels cannot simply replace or combine
  // with those of the source. Placement alone has an exact role-exchange rule.
  for (const auto& track : base_animation_tracks()) {
    if ((track.owner == instance_id || track.owner == selected->source) &&
        (physics.rigid_body(selected->source) || physics.rope(selected->source))) return std::nullopt;
    if (track.owner == instance_id &&
        (!placement_track(track) ||
         !animatable_property_type(*this, instance_id, track.property))) return std::nullopt;
    if (track.owner == selected->source &&
        !animatable_property_type(*this, selected->source, track.property)) return std::nullopt;
  }

  Document candidate = *this;
  const auto instance = *selected;
  const auto source_id = instance.source;
  const auto* instance_board = candidate.owning_artboard(instance_id);
  const auto instance_parent = candidate.parent_of(instance_id);
  const auto* instance_siblings = instance_parent
      ? candidate.children_of(*instance_parent)
      : instance_board ? &instance_board->children : nullptr;
  if (!instance_board || !instance_siblings) return std::nullopt;
  const auto instance_position = std::ranges::find(*instance_siblings, instance_id);
  if (instance_position == instance_siblings->end()) return std::nullopt;
  const HierarchyTarget master_target{
      instance_board->id, instance_parent,
      static_cast<std::size_t>(instance_position - instance_siblings->begin())};

  // Both placements keep their original parent spaces. Do not copy the source's
  // placement into the new master or attempt world-space curve conversion.
  std::vector<AnimationTrack> source_placement;
  std::size_t content_tracks{};
  for (const auto& track : base_animation_tracks()) {
    if (track.owner != source_id) continue;
    if (placement_track(track)) source_placement.push_back(track);
    else ++content_tracks;
  }
  std::erase_if(candidate.mutable_animation_tracks(), [&](const auto& track) {
    return track.owner == source_id && placement_track(track);
  });
  const auto* content_board = candidate.owning_artboard(source_id);
  const auto content_parent = candidate.parent_of(source_id);
  const auto* content_siblings = content_parent ? candidate.children_of(*content_parent)
      : content_board ? &content_board->children : nullptr;
  if (!content_board || !content_siblings) return std::nullopt;
  const auto masters = candidate.copy_hierarchy_into(candidate, {source_id},
      {content_board->id, content_parent, content_siblings->size()});
  if (masters.size() != 1) return std::nullopt;
  const Uuid master_id = masters.front();
  candidate.detach(master_id);
  if (!candidate.attach(master_id, master_target)) return std::nullopt;
  if (static_cast<std::size_t>(std::ranges::count(candidate.base_animation_tracks(), master_id,
                                                &AnimationTrack::owner)) != content_tracks)
    return std::nullopt;
  auto& tracks = candidate.mutable_animation_tracks();
  tracks.insert(tracks.end(), source_placement.begin(), source_placement.end());
  for (auto& track : tracks)
    if (track.owner == instance_id) track.owner = master_id;
  auto* master_object = candidate.mutable_object_of(master_id);
  if (!master_object) return std::nullopt;
  master_object->transform = instance.transform;
  master_object->name = instance.name.ends_with(" Instance")
      ? instance.name.substr(0, instance.name.size() - 9)
      : instance.name + " Master";

  const auto instance_children = instance.children;
  if (!instance_children.empty()) {
    const auto* master_children = candidate.children_of(master_id);
    if (!master_children) return std::nullopt;
    std::size_t insertion = master_children->size();
    for (const auto& child : instance_children) {
      if (candidate.effective_lock(child, LockScope::hierarchy))
        return std::nullopt;
      candidate.detach(child);
      if (!candidate.attach(child,
                            {master_target.artboard, master_id, insertion++}))
        return std::nullopt;
    }
  }
  if (!candidate.erase_nodes({instance_id})) return std::nullopt;

  const auto* source_object_ptr = candidate.object_of(source_id);
  const auto* source_board = candidate.owning_artboard(source_id);
  const auto source_parent = candidate.parent_of(source_id);
  const auto* source_siblings = source_parent
      ? candidate.children_of(*source_parent)
      : source_board ? &source_board->children : nullptr;
  if (!source_object_ptr || !source_board || !source_siblings)
    return std::nullopt;
  const VectoObjectIntent source_object = *source_object_ptr;
  const auto source_position = std::ranges::find(*source_siblings, source_id);
  if (source_position == source_siblings->end()) return std::nullopt;
  const HierarchyTarget source_target{
      source_board->id, source_parent,
      static_cast<std::size_t>(source_position - source_siblings->begin())};

  if (!source_object.children.empty() &&
      !candidate.erase_nodes(source_object.children))
    return std::nullopt;
  candidate.detach(source_id);
  const auto erase_source = [&](auto& values) {
    const auto source = [&](const auto& value) { return value.id == source_id; };
    if constexpr (requires { values.values(); }) candidate.erase_where(values, source);
    else std::erase_if(values, source);
  };
  erase_source(candidate.texts_);
  erase_source(candidate.groups_);
  erase_source(candidate.bends_);
  erase_source(candidate.booleans_);
  erase_source(candidate.blends_);
  erase_source(candidate.generate_modifiers_);
  erase_source(candidate.effectors_);
  erase_source(candidate.fields_);
  erase_source(candidate.primitives_);
  erase_source(candidate.paths_);
  erase_source(candidate.images_);
  erase_source(candidate.paint_layers_);
  erase_source(candidate.point_clouds_);
  erase_source(candidate.point_generators_);
  erase_source(candidate.masks_);
  erase_source(candidate.splines_3d_);
  candidate.appearance.erase_appearances({source_id});
  // Roles were copied with the authored content; the old owner now becomes an Instance.
  (void)candidate.solids.remove_solid(source_id);
  (void)candidate.planes.remove_plane(source_id);
  (void)candidate.area_lights.remove_area_light(source_id);
  (void)candidate.layers_3d.remove(source_id);
  candidate.prune_animation_layers();
  std::erase_if(candidate.mutable_animation_tracks(), [&](const auto& track) {
    if (track.owner == source_id) return !placement_track(track);
    return !candidate.contains_node(track.owner) && !candidate.find_animation_layer(track.owner) &&
           !candidate.appearance.find_style_definition(track.owner) &&
           !candidate.find_artboard(track.owner) && !candidate.swatches.find_swatch(track.owner) &&
           !candidate.surface_materials.find(track.owner);
  });

  InstanceIntent former_master;
  former_master.id = source_id;
  former_master.name = source_object.name + " Instance";
  former_master.transform = source_object.transform;
  former_master.source = master_id;
  candidate.append(candidate.instances_, std::move(former_master));
  candidate.mark_changed({}, true);
  if (!candidate.attach(source_id, source_target) || !candidate.finite()) return std::nullopt;

  *this = std::move(candidate);
  mark_changed({master_id, source_id}, true);
  return master_id;
}

}  // namespace vecto::core
