#include "vecto/core/mask_object.hpp"
#include "vecto/core/spline_3d.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/selection_object.hpp"
#include "vecto/core/unrendered_objects.hpp"
#include "vecto/core/instance_overrides.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/deformer_target_animation.hpp"
#include "vecto/core/grid_warp_animation.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/time_field_dependencies.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics_force.hpp"
#include "replacement_validation.hpp"
#include "layer_3d_document.hpp"
#include "solid_tags.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace vecto::core {
namespace {

using detail::finite_transform;

bool valid_group_replacement(const GroupIntent& value) {
  // The common object state Document::finite() requires (opacity's range also refuses NaN).
  if (!finite_transform(value.transform) || !(value.opacity >= 0.0 && value.opacity <= 1.0))
    return false;
  return valid_particles_3d_group(value) && valid_selection_group(value) && valid_dimension_group(value) && valid_composition_group(value) && valid_drawing_group(value) && valid_bone_group(value) && valid_pattern_group(value) &&
      !(value.camera && (!valid_camera(*value.camera) || !value.transform.spatial.enabled ||
                        !value.children.empty() || value.layout || value.perspective ||
                        value.filter_layer || value.recording || value.editorial || value.composition)) &&
      !(value.layout && (!valid_layout(*value.layout) || value.filter_layer)) &&
      valid_layout_item(value.layout_item) &&
      !(value.perspective && (!valid_perspective(*value.perspective) || value.layout ||
                              value.filter_layer || value.recording)) &&
      !(value.recording && (!valid_recording_overlay(*value.recording) || value.layout ||
                            value.filter_layer)) &&
       valid_filter_layer_group(value);
}

}  // namespace

bool Document::replace_text(const Uuid& id, TextIntent replacement) noexcept {
  auto* found = mutable_find<TextIntent>(id);
  if (replacement.id != id || !detail::valid_text_replacement(replacement, found)) return false;
  *found = std::move(replacement);
  mark_changed({id}, false); return true;
}

bool Document::replace_texts(std::vector<TextIntent> replacements) noexcept {
  if (replacements.empty()) return false;
  std::vector<Uuid> changed;
  for (const auto& replacement : replacements) {
    if (!detail::valid_text_replacement(replacement, find_text(replacement.id))) return false;
    changed.push_back(replacement.id);
  }
  for (auto& replacement : replacements) {
    const Uuid id = replacement.id;
    *mutable_find<TextIntent>(id) = std::move(replacement);
  }
  mark_changed(std::move(changed), false); return true;
}

bool Document::replace_group(const Uuid& id, GroupIntent replacement) noexcept {
  auto* found = mutable_find<GroupIntent>(id);
  if (replacement.id != id || !detail::same_hierarchy(replacement, found) ||
      !valid_group_replacement(replacement)) return false;
  // Motion Tracker markers live in footage space: the tracker's own transform stays identity.
  if (motion_tracking.find(id)) replacement.transform = found->transform;
  const auto before = *found;
  *found = std::move(replacement);
  if (!valid_3d_state(*this) || (found->composition && !finite())) { *found = before; return false; }
  if (found->filter_layer && !appearance.appearance_of(id))
    append(appearances_, ObjectAppearanceIntent{id, {}, {}});
  // A plain Null's rig shape is drawn only as a canvas overlay; graphs can read its controls.
  auto shape_only = before;
  shape_only.null_display = found->null_display;
  if (shape_only == *found && plain_null(*found) && !graph_reads_object(*this, id)) record_change({id}, false, true, false);
  else mark_object_changed({id});
  return true;
}

bool Document::rename_node(const Uuid& id, std::string name, std::string* error) {
  if (error) error->clear();
  if (std::ranges::all_of(name, [](unsigned char c) { return std::isspace(c) != 0; })) return false;
  auto* found = mutable_object_of(id);
  if (!found || found->name == name) return false;
  // Name paths may change Selection Object membership, and graph Child steps what they find, even
  // when this object did not previously match. One nothing reads, matched by none before or
  // after, changes no frame.
  const bool member = selection_object_member(*this, id) || graph_child_name(*this, found->name);
  if (!rename_graph_references(*this, id, name)) {
    if (error) *error = "Cannot rename: a shared graph reference would resolve differently across its placements.";
    return false;
  }
  found->name = std::move(name);
  if (!member && unrendered_object(*this, id, UnrenderedEdit::values) != UnrenderedObject::none) {
    record_change({id}, false, true, false);
    return true;
  }
  std::vector<Uuid> changed{id};
  for (const auto& group : groups_) if (group.selection_object) changed.push_back(group.id);
  mark_changed(std::move(changed), false);
  return true;
}

bool Document::replace_instance(const Uuid& id, InstanceIntent replacement) noexcept {
  auto* found = mutable_find<InstanceIntent>(id);
  if (!found || replacement.id != id || replacement.parent != found->parent ||
      replacement.children != found->children || replacement.overrides != found->overrides ||
      !contains_node(replacement.source)) return false;
  const auto before = *found;
  *found = std::move(replacement);
  if (!finite()) { *found = before; return false; }
  mark_changed({id}, false);
  return true;
}

bool Document::set_instance_sources(const std::vector<Uuid>& ids,
                                    const Uuid& source) noexcept {
  if (ids.empty() || !contains_node(source)) return false;
  Document candidate = *this;
  std::vector<Uuid> changed;
  changed.reserve(ids.size());
  for (const auto& id : ids) {
    auto* instance = candidate.mutable_find<InstanceIntent>(id);
    if (!instance || id == source) return false;
    instance->source = source;
    changed.push_back(id);
  }
  if (!candidate.finite()) return false;
  *this = std::move(candidate);
  mark_changed(std::move(changed), false);
  return true;
}

bool Document::set_instance_overrides(const Uuid& id, std::vector<InstanceOverride> overrides) {
  const auto* found = find_instance(id);
  if (!found) return false;
  InstanceIntent candidate = *found;
  candidate.overrides = std::move(overrides);
  if (!valid_instance_overrides(*this, candidate)) return false;
  mutable_find<InstanceIntent>(id)->overrides = std::move(candidate.overrides);
  mark_changed({id}, false);
  return true;
}

bool Document::replace_parameter_batch(
    std::vector<TextIntent> texts,
    std::vector<GroupIntent> groups, std::vector<InstanceIntent> instances,
    std::vector<BendIntent> bends, std::vector<BooleanIntent> booleans,
    std::vector<PrimitiveIntent> primitives, std::vector<PathIntent> paths,
    std::vector<GenerateModifierIntent> generate_modifiers,
    std::vector<EffectorIntent> effectors, std::vector<FieldIntent> fields,
    std::vector<BlendIntent> blends, std::vector<ImageIntent> images,
    std::vector<PhysicsForceIntent> forces, std::vector<PointCloudIntent> point_clouds,
    std::vector<PointGeneratorIntent> point_generators,
    std::vector<PaintLayerIntent> paint_layers, std::vector<MaskObjectIntent> mask_objects) noexcept {
  if (!point_clouds.empty() || !point_generators.empty()) {
    Document validation = *this;
    for (const auto& p : point_clouds) if (!validation.replace_point_cloud(p.id,p)) return false;
    for (const auto& p : point_generators) if (!validation.replace_point_generator(p.id,p)) return false;
  }
  using detail::same_hierarchy;
  for (const auto& replacement : mask_objects)
    if (!same_hierarchy(replacement, this->masks.find(replacement.id)) || !valid_mask_object(replacement)) return false;
  for (const auto& replacement : forces)
    if (!same_hierarchy(replacement, physics.find_physics_force(replacement.id)) ||
        !valid_force(replacement)) return false;
  for (const auto& replacement : images)
    if (!same_hierarchy(replacement, raster.find_image(replacement.id)) || !valid_image(replacement) ||
        !finite_transform(replacement.transform)) return false;
  for (const auto& replacement : paint_layers) {
    const auto* found = raster.find_paint_layer(replacement.id);
    if (!same_hierarchy(replacement, found) || !valid_paint_layer(replacement) ||
        !finite_transform(replacement.transform) || replacement.format != found->format ||
        // Density changes only with resampled pixels (Pattern Quality upscaling);
        // a layer without pixels has nothing to resample.
        (replacement.density != found->density && same_paint_tiles(replacement.tiles, found->tiles) &&
         (!found->tiles.empty() || (found->indexed && !found->indexed->tiles.empty())))) return false;
  }
  for (const auto& replacement : texts)
    if (!detail::valid_text_replacement(replacement, find_text(replacement.id))) return false;
  for (const auto& replacement : groups) {
    if (!same_hierarchy(replacement, find_group(replacement.id)) ||
        !valid_group_replacement(replacement)) return false;
  }
  for (const auto& replacement : instances) {
    const auto* found = find_instance(replacement.id);
    if (!found || replacement.parent != found->parent ||
        replacement.children != found->children ||
        replacement.source != found->source || replacement.overrides != found->overrides ||
        !contains_node(replacement.source)) return false;
  }
  for (const auto& replacement : bends)
    if (!detail::valid_bend_replacement(*this, replacement, find_bend(replacement.id)))
      return false;
  for (const auto& replacement : booleans)
    if (!detail::valid_boolean_replacement(replacement, find_boolean(replacement.id)))
      return false;
  bool blend_paint_only = false;
  if (!blends.empty()) {
    Document validation = *this;
    if (!validation.replace_blends(blends)) return false;
    blend_paint_only = !validation.last_change_affects_geometry() &&
        texts.empty() && groups.empty() && instances.empty() && bends.empty() && booleans.empty() &&
        primitives.empty() && paths.empty() && generate_modifiers.empty() && effectors.empty() &&
        fields.empty() && images.empty() && forces.empty() && point_clouds.empty() && point_generators.empty() &&
        paint_layers.empty() && mask_objects.empty();
  }
  for (const auto& replacement : primitives)
    if (!detail::valid_primitive_replacement(replacement, find_primitive(replacement.id)))
      return false;
  // A 3D Spline's flattened curve is edited as a Path; its local Z stays with it.
  for (const auto& replacement : paths)
    if (!detail::valid_path_replacement(replacement, find_curve(*this, replacement.id))) return false;
  if (!generate_modifiers.empty()) {
    Document validation = *this;
    if (!validation.replace_generate_modifiers(generate_modifiers)) return false;
  }
  for (const auto& replacement : effectors)
    if (!detail::valid_effector_replacement(replacement, find_effector(replacement.id)))
      return false;
  for (const auto& replacement : fields)
    if (!detail::valid_field_replacement(*this, replacement, find_field(replacement.id), fields))
      return false;
  // Instances and composition groups are checked for finiteness after the
  // replacement, as the single-object setters do.
  if (!instances.empty() || !groups.empty()) {
    Document validation = *this;
    for (const auto& value : groups)
      *validation.mutable_find<GroupIntent>(value.id) = value;
    for (const auto& value : instances)
      *validation.mutable_find<InstanceIntent>(value.id) = value;
    if (!valid_3d_state(validation)) return false;
    if ((!instances.empty() || std::ranges::any_of(groups, [](const auto& value) {
          return value.composition.has_value();
        })) && (!validation.finite())) return false;
  }
  std::vector<Uuid> changed;
  if (std::ranges::any_of(point_generators, [&](const auto& value) {
        return !same_procedural_geometry_references(*find_point_generator(value.id), value);
      })) {
    Document validation = *this;
    for (const auto& value : point_generators)
      *validation.mutable_find<PointGeneratorIntent>(value.id) = value;
    for (const auto& value : generate_modifiers)
      *validation.mutable_find<GenerateModifierIntent>(value.id) = value;
    if (!validation.finite()) return false;
  }
  for (auto& p : point_clouds) {
    changed.push_back(p.id); *mutable_find<PointCloudIntent>(p.id)=std::move(p);
  }
  for (auto& p : point_generators) {
    changed.push_back(p.id); *mutable_find<PointGeneratorIntent>(p.id)=std::move(p);
  }
  changed.reserve(texts.size() + groups.size() + instances.size() +
                    bends.size() + booleans.size() + blends.size() + primitives.size() + paths.size() +
                    generate_modifiers.size() + effectors.size() + fields.size() + images.size() + forces.size());
  for (auto& replacement : texts) {
    const Uuid id = replacement.id;
    changed.push_back(id);
    *mutable_find<TextIntent>(id) = std::move(replacement);
  }
  for (auto& replacement : groups) {
    const Uuid id = replacement.id;
    changed.push_back(id);
    if (motion_tracking.find(id)) replacement.transform = find_group(id)->transform;
    *mutable_find<GroupIntent>(id) = std::move(replacement);
    if (find_group(id)->filter_layer && !appearance.appearance_of(id))
      append(appearances_, ObjectAppearanceIntent{id, {}, {}});
  }
  for (auto& replacement : instances) {
    changed.push_back(replacement.id);
    *mutable_find<InstanceIntent>(replacement.id) = std::move(replacement);
  }
  for (auto& replacement : bends) {
    changed.push_back(replacement.id);
    *mutable_find<BendIntent>(replacement.id) = std::move(replacement);
  }
  for (auto& replacement : booleans) {
    const Uuid id = replacement.id;
    changed.push_back(id);
    *mutable_find<BooleanIntent>(id) = std::move(replacement);
  }
  for (auto& replacement : blends) {
    changed.push_back(replacement.id);
    *mutable_find<BlendIntent>(replacement.id) = std::move(replacement);
  }
  for (auto& replacement : generate_modifiers) {
    changed.push_back(replacement.id);
    *mutable_find<GenerateModifierIntent>(replacement.id) =
        std::move(replacement);
  }
  if (std::ranges::any_of(generate_modifiers_, [&](const auto& value) {
        return value.kind == GenerateModifierKind::path_outline &&
            !appearance.appearance_of(value.id);
      }))
    appearance.migrate_legacy_appearances();
  for (auto& replacement : effectors) {
    changed.push_back(replacement.id);
    *mutable_find<EffectorIntent>(replacement.id) = std::move(replacement);
  }
  for (auto& replacement : fields) {
    changed.push_back(replacement.id);
    *mutable_find<FieldIntent>(replacement.id) = std::move(replacement);
  }
  for (auto& replacement : primitives) {
    const Uuid id = replacement.id;
    changed.push_back(id);
    *mutable_find<PrimitiveIntent>(id) = std::move(replacement);
  }
  for (auto& replacement : paths) {
    const Uuid id = replacement.id;
    changed.push_back(id);
    *mutable_curve(*this, id) = std::move(replacement);
    if (auto* spline = mutable_find<Spline3DIntent>(id)) normalize_spline_3d_depth(*spline);
  }
  for (auto& replacement : images) {
    const auto id = replacement.id; changed.push_back(id);
    *mutable_find<ImageIntent>(id) = std::move(replacement);
  }
  for (auto& replacement : paint_layers) {
    const auto id = replacement.id; changed.push_back(id);
    *mutable_find<PaintLayerIntent>(id) = std::move(replacement);
  }
  for (auto& replacement : forces) {
    const auto id = replacement.id; changed.push_back(id);
    *mutable_find<PhysicsForceIntent>(id) = std::move(replacement);
  }
  std::vector<std::pair<MaskObjectIntent, AffineTransform>> carried;
  for (auto& replacement : mask_objects) {
    const auto id = replacement.id; changed.push_back(id);
    const auto before = world_matrix(id);
    if (before && this->masks.find(id)->transform != replacement.transform) carried.emplace_back(replacement, *before);
    *mutable_find<MaskObjectIntent>(id) = std::move(replacement);
  }
  // Stay with source Masks carry their sources, unless this batch moves them too.
  for (const auto& [mask, before] : carried) {
    if (const auto source = carry_mask_source(*this, mask, before, changed)) changed.push_back(*source);
  }
  if (changed.empty()) return false;
  if (blend_paint_only) mark_paint_changed(std::move(changed));
  else mark_object_changed(std::move(changed));
  return true;
}

}  // namespace vecto::core
