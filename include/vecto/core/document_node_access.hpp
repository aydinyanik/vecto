#pragma once

#include <type_traits>
#include <utility>

#include "vecto/core/document.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/match_const.hpp"

namespace vecto::core {

template <class T> const T* Document::find_node(const Uuid& id) const noexcept {
  const T* found = nullptr;
  if constexpr (std::is_same_v<T, TextIntent>) found = find_text(id);
  else if constexpr (std::is_same_v<T, GroupIntent>) found = find_group(id);
  else if constexpr (std::is_same_v<T, InstanceIntent>) found = find_instance(id);
  else if constexpr (std::is_same_v<T, BendIntent>) found = find_bend(id);
  else if constexpr (std::is_same_v<T, BooleanIntent>) found = find_boolean(id);
  else if constexpr (std::is_same_v<T, BlendIntent>) found = find_blend(id);
  else if constexpr (std::is_same_v<T, GenerateModifierIntent>) found = find_generate_modifier(id);
  else if constexpr (std::is_same_v<T, EffectorIntent>) found = find_effector(id);
  else if constexpr (std::is_same_v<T, FieldIntent>) found = find_field(id);
  else if constexpr (std::is_same_v<T, PrimitiveIntent>) found = find_primitive(id);
  else if constexpr (std::is_same_v<T, PathIntent>) found = find_path(id);
  else if constexpr (std::is_same_v<T, Spline3DIntent>) found = splines_3d.find(id);
  else if constexpr (std::is_same_v<T, PointCloudIntent>) found = find_point_cloud(id);
  else if constexpr (std::is_same_v<T, ImageIntent>) found = raster.find_image(id);
  else if constexpr (std::is_same_v<T, PaintLayerIntent>) found = raster.find_paint_layer(id);
  else if constexpr (std::is_same_v<T, PointGeneratorIntent>) found = find_point_generator(id);
  else if constexpr (std::is_same_v<T, PhysicsForceIntent>) found = physics.find_physics_force(id);
  else if constexpr (std::is_same_v<T, PhysicsConstraintIntent>) found = physics.find_physics_constraint(id);
  else if constexpr (std::is_same_v<T, MaskObjectIntent>) found = masks.find(id);
  else if constexpr (std::is_same_v<T, ArtboardIntent>) found = find_artboard(id);
  else if constexpr (std::is_same_v<T, StyleDefinitionIntent>) found = appearance.find_style_definition(id);
  else if constexpr (std::is_same_v<T, StyleTagIntent>) found = appearance.find_style_tag(id);
  else if constexpr (std::is_same_v<T, RigidBodyIntent>) found = physics.rigid_body(id);
  else if constexpr (std::is_same_v<T, SolidIntent>) found = solids.solid(id);
  else if constexpr (std::is_same_v<T, PlaneIntent>) found = planes.plane(id);
  else if constexpr (std::is_same_v<T, AreaLightIntent>) found = area_lights.area_light(id);
  else if constexpr (std::is_same_v<T, Layer3DIntent>) found = layers_3d.find(id);
  else if constexpr (std::is_same_v<T, PhysicsWorldIntent>) found = physics.physics_world(id);
  else if constexpr (std::is_same_v<T, PhysicsBakeIntent>) found = physics.physics_bake(id);
  else if constexpr (std::is_same_v<T, RopeIntent>) found = physics.rope(id);
  else if constexpr (std::is_same_v<T, FluidIntent>) found = physics.fluid(id);
  else if constexpr (std::is_same_v<T, AttachmentTag>) found = attachments.attachment_tag(id);
  else if constexpr (std::is_same_v<T, AttachmentRole>) found = attachments.attachment_role(id);
  else if constexpr (std::is_same_v<T, NodeGraphTag>) found = find_node_group(id);
  else if constexpr (std::is_same_v<T, SwatchIntent>) found = swatches.find_swatch(id);
  else if constexpr (std::is_same_v<T, SwatchGroupIntent>) found = swatches.find_swatch_group(id);
  else static_assert(!sizeof(T), "find_node: unsupported intent type");
  return found;
}

template <class T> auto& Document::store_of() noexcept {
  if constexpr (std::is_same_v<T, TextIntent>) return texts_;
  else if constexpr (std::is_same_v<T, GroupIntent>) return groups_;
  else if constexpr (std::is_same_v<T, InstanceIntent>) return instances_;
  else if constexpr (std::is_same_v<T, BendIntent>) return bends_;
  else if constexpr (std::is_same_v<T, BooleanIntent>) return booleans_;
  else if constexpr (std::is_same_v<T, BlendIntent>) return blends_;
  else if constexpr (std::is_same_v<T, GenerateModifierIntent>) return generate_modifiers_;
  else if constexpr (std::is_same_v<T, EffectorIntent>) return effectors_;
  else if constexpr (std::is_same_v<T, FieldIntent>) return fields_;
  else if constexpr (std::is_same_v<T, PrimitiveIntent>) return primitives_;
  else if constexpr (std::is_same_v<T, PathIntent>) return paths_;
  else if constexpr (std::is_same_v<T, Spline3DIntent>) return splines_3d_;
  else if constexpr (std::is_same_v<T, PointCloudIntent>) return point_clouds_;
  else if constexpr (std::is_same_v<T, ImageIntent>) return images_;
  else if constexpr (std::is_same_v<T, PaintLayerIntent>) return paint_layers_;
  else if constexpr (std::is_same_v<T, PointGeneratorIntent>) return point_generators_;
  else if constexpr (std::is_same_v<T, PhysicsForceIntent>) return physics_forces_;
  else if constexpr (std::is_same_v<T, PhysicsConstraintIntent>) return physics_constraints_;
  else if constexpr (std::is_same_v<T, MaskObjectIntent>) return masks_;
  else if constexpr (std::is_same_v<T, ObjectAppearanceIntent>) return appearances_;
  else if constexpr (std::is_same_v<T, ArtboardIntent>) return artboards_;
  else if constexpr (std::is_same_v<T, StyleDefinitionIntent>) return style_definitions_;
  else if constexpr (std::is_same_v<T, StyleTagIntent>) return style_tags_;
  else if constexpr (std::is_same_v<T, RigidBodyIntent>) return rigid_bodies_;
  else if constexpr (std::is_same_v<T, SolidIntent>) return solids_;
  else if constexpr (std::is_same_v<T, PlaneIntent>) return planes_;
  else if constexpr (std::is_same_v<T, AreaLightIntent>) return area_lights_;
  else if constexpr (std::is_same_v<T, Layer3DIntent>) return layers_3d_;
  else if constexpr (std::is_same_v<T, PhysicsWorldIntent>) return physics_worlds_;
  else if constexpr (std::is_same_v<T, PhysicsBakeIntent>) return physics_bakes_;
  else if constexpr (std::is_same_v<T, RopeIntent>) return ropes_;
  else if constexpr (std::is_same_v<T, FluidIntent>) return fluids_;
  else if constexpr (std::is_same_v<T, AttachmentTag>) return attachment_tags_;
  else if constexpr (std::is_same_v<T, AttachmentRole>) return attachment_roles_;
  else if constexpr (std::is_same_v<T, NodeGraphTag>) return node_groups_;
  else static_assert(!sizeof(T), "store_of: unsupported intent type");
}

template <class T, class F> void Document::mutable_for_each(F&& edit) {
  for (auto& value : store_of<T>()) edit(value);
}

// The const lookup finds the element in the possibly shared store; the same
// position is then returned from this document's detached store.
template <class T> T* Document::mutable_find(const Uuid& id) {
  const T* found = find_node<T>(id);
  if (!found) return nullptr;
  const auto position = [found](const std::vector<T>& shared) {
    return static_cast<std::size_t>(found - shared.data());
  };
  if constexpr (std::is_same_v<T, SwatchIntent> || std::is_same_v<T, SwatchGroupIntent>) {
    return swatches.mutable_resource(found);
  } else {
    auto& store = store_of<T>();
    return &store[position(std::as_const(store).values())];
  }
}

template <class T, class D> match_const_t<D, T>* find_in(D& doc, const Uuid& id) noexcept(std::is_const_v<D>) {
  if constexpr (std::is_const_v<D>) return doc.template find_node<T>(id);
  else return doc.template mutable_find<T>(id);
}
template <class D> match_const_t<D, VectoObjectIntent>* object_in(D& doc, const Uuid& id) noexcept(std::is_const_v<D>) {
  if constexpr (std::is_const_v<D>) return doc.object_of(id);
  else return doc.mutable_object_of(id);
}
template <class D> match_const_t<D, ObjectAppearanceIntent>* appearance_in(D& doc, const Uuid& owner) noexcept(std::is_const_v<D>) {
  if constexpr (std::is_const_v<D>) return doc.appearance.appearance_of(owner);
  else return doc.appearance.mutable_appearance_of(owner);
}
template <class D> match_const_t<D, TransformIntent>* transform_in(D& doc, const Uuid& node) noexcept(std::is_const_v<D>) {
  if constexpr (std::is_const_v<D>) return doc.transform_of(node);
  else return doc.mutable_transform(node);
}
template <class D>
match_const_t<D, std::vector<AppearanceEntry>>* appearance_entries_in(D& doc, const AppearanceTarget& target) noexcept(std::is_const_v<D>) {
  if constexpr (std::is_const_v<D>) return doc.appearance.appearance_entries(target);
  else return doc.appearance.mutable_appearance_entries(target);
}
template <class D>
match_const_t<D, std::vector<EffectEntry>>* effect_entries_in(D& doc, const Uuid& style_or_definition) noexcept(std::is_const_v<D>) {
  if constexpr (std::is_const_v<D>) return doc.effects.effect_entries(style_or_definition);
  else return doc.effects.mutable_effect_entries(style_or_definition);
}
template <class D> match_const_t<D, PointSourceIntent>* point_source_in(D& doc, const Uuid& id) noexcept(std::is_const_v<D>) {
  if (auto* cloud = find_in<PointCloudIntent>(doc, id)) return cloud;
  return find_in<PointGeneratorIntent>(doc, id);
}

template <class Self, class F> bool Document::visit_indexed(Self& self, const Uuid& id, F& visit) {
  using detail::IndexedKind;
  const auto* entry = self.index_ ? self.index_->object(id) : nullptr;
  if (!entry) return false;
  const void* record = nullptr;
  if constexpr (std::is_const_v<Self>)
    if (self.node_overlay_)
      if (const auto* found = self.node_overlay_->find(id); found && found->kind == entry->kind)
        record = found->value.get();
  switch (const auto at = entry->position; entry->kind) {
  case IndexedKind::physics_force: visit(overlaid(self.physics_forces_[at], record)); return true;
  case IndexedKind::physics_constraint: visit(overlaid(self.physics_constraints_[at], record)); return true;
  case IndexedKind::text: visit(overlaid(self.texts_[at], record)); return true;
  case IndexedKind::group: visit(overlaid(self.groups_[at], record)); return true;
  case IndexedKind::instance: visit(overlaid(self.instances_[at], record)); return true;
  case IndexedKind::bend: visit(overlaid(self.bends_[at], record)); return true;
  case IndexedKind::boolean: visit(overlaid(self.booleans_[at], record)); return true;
  case IndexedKind::blend: visit(overlaid(self.blends_[at], record)); return true;
  case IndexedKind::generate_modifier: visit(overlaid(self.generate_modifiers_[at], record)); return true;
  case IndexedKind::effector: visit(overlaid(self.effectors_[at], record)); return true;
  case IndexedKind::field: visit(overlaid(self.fields_[at], record)); return true;
  case IndexedKind::primitive: visit(overlaid(self.primitives_[at], record)); return true;
  case IndexedKind::path: visit(overlaid(self.paths_[at], record)); return true;
  case IndexedKind::image: visit(overlaid(self.images_[at], record)); return true;
  case IndexedKind::paint_layer: visit(overlaid(self.paint_layers_[at], record)); return true;
  case IndexedKind::point_generator: visit(overlaid(self.point_generators_[at], record)); return true;
  case IndexedKind::point_cloud: visit(overlaid(self.point_clouds_[at], record)); return true;
  case IndexedKind::mask: visit(overlaid(self.masks_[at], record)); return true;
  case IndexedKind::spline_3d: visit(overlaid(self.splines_3d_[at], record)); return true;
  case IndexedKind::appearance: break;
  }
  return false;
}

}  // namespace vecto::core
