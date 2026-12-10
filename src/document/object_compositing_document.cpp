#include "vecto/core/document.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/image_intent.hpp"

#include <algorithm>
#include <unordered_set>

namespace vecto::core {

bool Document::supports_child_clipping(const Uuid& id) const noexcept {
  return find_primitive(id) || find_path(id) ||
      find_text(id) || raster.find_image(id);
}

bool Document::set_object_clipping(const Uuid& id,
    std::optional<bool> clip_children, std::optional<IgnoreClip> ignore_clip) {
  auto* object = mutable_object_of(id);
  if (!object || effective_lock(id, LockScope::full_branch) ||
      (clip_children && !supports_child_clipping(id)) ||
      (ignore_clip && ignore_clip_name(*ignore_clip).empty())) return false;
  if ((!clip_children || object->clip_children == *clip_children) &&
      (!ignore_clip || object->ignore_clip == *ignore_clip)) return true;
  if (clip_children) object->clip_children = *clip_children;
  if (ignore_clip) object->ignore_clip = *ignore_clip;
  // Scope topology changes require branch evaluation; canonical path caches
  // remain reusable because no geometry intent changed.
  mark_changed({id}, false);
  return true;
}

bool Document::set_fill_reference(const std::vector<Uuid>& ids, bool value) {
  if (ids.empty() || !std::ranges::all_of(ids, [&](const Uuid& id) { return object_of(id) != nullptr; })) return false;
  bool changed = false;
  for (const auto& id : ids) {
    auto* object = mutable_object_of(id);
    changed |= object->fill_reference != value;
    object->fill_reference = value;
  }
  // Tool state only: nothing evaluates differently.
  if (changed) mark_changed(ids, false);
  return changed;
}

bool Document::set_guide(const std::vector<Uuid>& ids, bool value) {
  if (ids.empty() || !std::ranges::all_of(ids, [&](const Uuid& id) { return object_of(id) != nullptr; })) return false;
  bool changed = false;
  for (const auto& id : ids) {
    auto* object = mutable_object_of(id);
    changed |= object->guide != value;
    object->guide = value;
  }
  // Only output evaluation reads it; the canvas shows guides unchanged.
  if (changed) mark_changed(ids, false);
  return changed;
}

bool Document::set_object_precision(const std::vector<Uuid>& ids,
                                    std::optional<CompositingPrecision> value) {
  if (ids.empty() || (value && !parse_compositing_precision(compositing_precision_name(*value))) ||
      !std::ranges::all_of(ids, [&](const Uuid& id) {
        return object_of(id) != nullptr && !effective_lock(id, LockScope::full_branch);
      })) return false;
  std::vector<Uuid> repainted;
  for (const auto& id : ids) {
    auto* object = mutable_object_of(id);
    if (object->precision == value) continue;
    object->precision = value;
    // Descendants inherit it, so their offscreen work repaints too.
    for (std::vector<Uuid> pending{id}; !pending.empty();) {
      const auto node = pending.back();
      pending.pop_back();
      repainted.push_back(node);
      if (const auto* branch = object_of(node))
        pending.insert(pending.end(), branch->children.begin(), branch->children.end());
    }
  }
  if (repainted.empty()) return false;
  mark_paint_changed(std::move(repainted));
  return true;
}

std::unordered_map<Uuid, CompositingPrecision> Document::precision_overrides() const {
  std::vector<Uuid> explicit_roots;
  const auto scan = [&](const auto& store) {
    for (const auto& object : store) if (object.precision) explicit_roots.push_back(object.id);
  };
  scan(physics_forces_); scan(physics_constraints_); scan(texts_); scan(groups_); scan(instances_);
  scan(bends_); scan(booleans_); scan(blends_); scan(generate_modifiers_); scan(effectors_);
  scan(fields_); scan(primitives_); scan(paths_); scan(images_); scan(paint_layers_);
  scan(point_generators_); scan(point_clouds_); scan(masks_);
  scan(splines_3d_);
  std::unordered_map<Uuid, CompositingPrecision> result;
  for (const auto& root : explicit_roots) {
    const auto* object = object_of(root);
    if (!object || !object->precision) continue;
    // A descendant with its own override resolves its branch from its own root.
    for (std::vector<Uuid> pending{root}; !pending.empty();) {
      const auto node = pending.back();
      pending.pop_back();
      const auto* branch = object_of(node);
      if (!branch || (node != root && branch->precision)) continue;
      result[node] = *object->precision;
      pending.insert(pending.end(), branch->children.begin(), branch->children.end());
    }
  }
  return result;
}

std::optional<double> Document::opacity_of(const Uuid& node) const noexcept {
  const auto* object = object_of(node);
  return object ? std::optional<double>{object->opacity} : std::nullopt;
}

std::optional<BlendMode> Document::blend_mode_of(const Uuid& node) const noexcept {
  const auto* object = object_of(node);
  return object ? std::optional<BlendMode>{object->blend_mode} : std::nullopt;
}

bool Document::set_object_compositing(
    const std::vector<Uuid>& ids, std::optional<double> opacity,
    std::optional<BlendMode> blend_mode) {
  if (ids.empty() || (!opacity && !blend_mode) ||
      (opacity && (!is_finite(*opacity) || *opacity < 0.0 || *opacity > 1.0)) ||
      (blend_mode && *blend_mode != BlendMode::pass_through &&
       !is_public_blend_mode(*blend_mode))) return false;

  std::vector<VectoObjectIntent*> objects;
  std::vector<Uuid> changed;
  std::unordered_set<std::string> unique;
  objects.reserve(ids.size());
  for (const auto& id : ids) {
    if (!unique.insert(id.text()).second) continue;
    auto* found = mutable_object_of(id);
    if (!found || effective_lock(id, LockScope::full_branch) ||
        (blend_mode && !supports_object_blend_mode(*this, id, *blend_mode))) return false;
    objects.push_back(found);
    changed.push_back(id);
  }
  if (objects.empty()) return false;
  const bool changed_any = std::ranges::any_of(objects, [&](const auto* object) {
    return (opacity && object->opacity != *opacity) ||
        (blend_mode && object->blend_mode != *blend_mode);
  });
  if (!changed_any) return false;
  for (auto* object : objects) {
    if (opacity) object->opacity = *opacity;
    if (blend_mode) object->blend_mode = *blend_mode;
  }
  mark_changed(std::move(changed), false);
  return true;
}

}  // namespace vecto::core
