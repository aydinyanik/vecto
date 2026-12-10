#pragma once

#include "vecto/core/mask_object.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"

#include <utility>
#include <vector>

namespace vecto::core {

// One dispatch for every authored object intent that owns a TransformIntent.
// Editors copy an intent, edit it and write it back through these helpers so a
// new transformable type is added in one place instead of per-editor chains.
template <class Fn>
bool visit_transformable_intent(const Document& document, const Uuid& id, Fn&& fn) {
#define VECTO_VISIT_INTENT(FIND) \
  if (const auto* intent = document.FIND(id)) { fn(*intent); return true; }
  VECTO_VISIT_INTENT(find_text)
  VECTO_VISIT_INTENT(find_group)
  VECTO_VISIT_INTENT(find_instance)
  VECTO_VISIT_INTENT(find_bend)
  VECTO_VISIT_INTENT(find_boolean)
  VECTO_VISIT_INTENT(find_blend)
  VECTO_VISIT_INTENT(find_generate_modifier)
  VECTO_VISIT_INTENT(find_effector)
  VECTO_VISIT_INTENT(find_field)
  VECTO_VISIT_INTENT(find_primitive)
  VECTO_VISIT_INTENT(find_path)
  VECTO_VISIT_INTENT(raster.find_image)
  VECTO_VISIT_INTENT(raster.find_paint_layer)
  VECTO_VISIT_INTENT(physics.find_physics_force)
  VECTO_VISIT_INTENT(find_point_cloud)
  VECTO_VISIT_INTENT(find_point_generator)
  VECTO_VISIT_INTENT(masks.find)
  // Visited as a 3D Spline; replace_intent and ObjectIntentBatch take its flattened
  // curve (the PathIntent part) and Document keeps its local Z.
  VECTO_VISIT_INTENT(splines_3d.find)
#undef VECTO_VISIT_INTENT
  return false;
}

inline bool replace_intent(Document& d, const Uuid& id, TextIntent v) { return d.replace_text(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, GroupIntent v) { return d.replace_group(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, InstanceIntent v) { return d.replace_instance(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, BendIntent v) { return d.replace_bend(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, BooleanIntent v) { return d.replace_boolean(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, BlendIntent v) { return d.replace_blend(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, GenerateModifierIntent v) { return d.replace_generate_modifier(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, EffectorIntent v) { return d.replace_effector(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, FieldIntent v) { return d.replace_field(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, PrimitiveIntent v) { return d.replace_primitive(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, PathIntent v) { return d.replace_path(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, ImageIntent v) { return d.raster.replace_image(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, PaintLayerIntent v) { return d.raster.replace_paint_layer(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid&, PhysicsForceIntent v) { return d.physics.replace_physics_force(std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, PointCloudIntent v) { return d.replace_point_cloud(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid& id, PointGeneratorIntent v) { return d.replace_point_generator(id, std::move(v)); }
inline bool replace_intent(Document& d, const Uuid&, MaskObjectIntent v) { return d.masks.replace(std::move(v)); }

enum class TransformReplace { replaced, rejected, not_transformable };

// Copies `id` from `source`, applies `edit` to its TransformIntent and replaces
// it in `target`. `source` may be `target` itself.
template <class Edit>
TransformReplace replace_object_transform(Document& target, const Document& source,
                                          const Uuid& id, Edit&& edit) {
  bool replaced = false;
  const bool found = visit_transformable_intent(source, id, [&](const auto& intent) {
    auto copy = intent;
    edit(copy.transform);
    replaced = replace_intent(target, id, std::move(copy));
  });
  if (!found) return TransformReplace::not_transformable;
  return replaced ? TransformReplace::replaced : TransformReplace::rejected;
}

// Collects intent copies for one atomic Document::replace_parameter_batch call.
struct ObjectIntentBatch final {
  std::vector<TextIntent> texts;
  std::vector<GroupIntent> groups;
  std::vector<InstanceIntent> instances;
  std::vector<BendIntent> bends;
  std::vector<BooleanIntent> booleans;
  std::vector<PrimitiveIntent> primitives;
  std::vector<PathIntent> paths;
  std::vector<GenerateModifierIntent> generate_modifiers;
  std::vector<EffectorIntent> effectors;
  std::vector<FieldIntent> fields;
  std::vector<BlendIntent> blends;
  std::vector<ImageIntent> images;
  std::vector<PhysicsForceIntent> forces;
  std::vector<PointCloudIntent> point_clouds;
  std::vector<PointGeneratorIntent> point_generators;
  std::vector<PaintLayerIntent> paint_layers;
  std::vector<MaskObjectIntent> masks;

  void add(TextIntent v) { texts.push_back(std::move(v)); }
  void add(GroupIntent v) { groups.push_back(std::move(v)); }
  void add(InstanceIntent v) { instances.push_back(std::move(v)); }
  void add(BendIntent v) { bends.push_back(std::move(v)); }
  void add(BooleanIntent v) { booleans.push_back(std::move(v)); }
  void add(PrimitiveIntent v) { primitives.push_back(std::move(v)); }
  void add(PathIntent v) { paths.push_back(std::move(v)); }
  void add(GenerateModifierIntent v) { generate_modifiers.push_back(std::move(v)); }
  void add(EffectorIntent v) { effectors.push_back(std::move(v)); }
  void add(FieldIntent v) { fields.push_back(std::move(v)); }
  void add(BlendIntent v) { blends.push_back(std::move(v)); }
  void add(ImageIntent v) { images.push_back(std::move(v)); }
  void add(PhysicsForceIntent v) { forces.push_back(std::move(v)); }
  void add(PointCloudIntent v) { point_clouds.push_back(std::move(v)); }
  void add(PointGeneratorIntent v) { point_generators.push_back(std::move(v)); }
  void add(PaintLayerIntent v) { paint_layers.push_back(std::move(v)); }
  void add(MaskObjectIntent v) { masks.push_back(std::move(v)); }

  // Adds a copy of the transformable object `id`, with `edit` applied to its
  // TransformIntent. Returns false when `id` is not a transformable object.
  template <class Edit>
  bool add_object(const Document& source, const Uuid& id, Edit&& edit) {
    return visit_transformable_intent(source, id, [&](const auto& intent) {
      auto copy = intent;
      edit(copy.transform);
      add(std::move(copy));
    });
  }
  bool add_object(const Document& source, const Uuid& id) {
    return add_object(source, id, [](TransformIntent&) {});
  }

  [[nodiscard]] bool commit(Document& document) && {
    return document.replace_parameter_batch(
        std::move(texts), std::move(groups), std::move(instances),
        std::move(bends), std::move(booleans), std::move(primitives), std::move(paths),
        std::move(generate_modifiers), std::move(effectors), std::move(fields),
        std::move(blends), std::move(images), std::move(forces), std::move(point_clouds),
        std::move(point_generators), std::move(paint_layers), std::move(masks));
  }
};

}  // namespace vecto::core
