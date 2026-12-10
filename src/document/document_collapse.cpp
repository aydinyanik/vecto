#include "vecto/core/object_constraint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/collapse.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/solid_intent.hpp"
#include "point_ids.hpp"

#include <algorithm>
#include <unordered_set>

namespace vecto::core {
ActionResult HierarchyFamily::collapse_eligibility(const std::vector<Uuid>& ids) const {
  if (ids.empty()) return {false, "Collapse: select an object first"};
  for (const auto& id : ids)
    if (!doc().contains_node(id)) return {false, "Collapse: selection contains an unavailable object or artboard"};
  const auto roots = doc().hierarchy_roots(ids);
  struct Pending final { Uuid id; bool procedural_input{}; };
  std::vector<Pending> pending;
  for (const auto& root : roots) pending.push_back({root, false});
  std::size_t count{};
  while (!pending.empty()) {
    const auto [id, procedural_input] = pending.back(); pending.pop_back();
    if (++count > 4096) return {false, "Collapse: subtree exceeds the 4096-object command budget"};
    if (const auto* primitive = doc().find_primitive(id);
        primitive && primitive->kind == PrimitiveKind::parametric_3d)
      return {false, "Collapse: parametric 3D shapes cannot become planar curves"};
    if (doc().effective_lock(id, LockScope::hierarchy) || doc().effective_lock(id, LockScope::transform) ||
        doc().effective_lock(id, LockScope::selection))
      return {false, "Collapse: selected subtree is locked"};
    if (!(doc().find_primitive(id) || doc().find_path(id) || doc().find_group(id) ||
          doc().find_bend(id) || doc().find_generate_modifier(id) || doc().find_boolean(id) || doc().find_blend(id) ||
          doc().find_text(id) ||
          (doc().find_point_generator(id) && (procedural_input || std::ranges::find(roots, id) != roots.end())) ||
          (procedural_input && (doc().raster.find_image(id) ||
              doc().find_instance(id) || doc().find_field(id) || doc().find_effector(id) || doc().find_point_cloud(id)))))
      return {false, "Collapse: this subtree contains an unsupported standalone object type"};
    if (const auto* group = doc().find_group(id); group && group->filter_layer)
      return {false, "Collapse: raster or temporal Filter Layers cannot become editable curves"};
    // Sampling physics/attachments requires simulation and a different coordinate
    // contract. Do not approximate them using the animation-only frame snapshot.
    std::size_t depth{};
    for (auto cursor = std::optional{id}; cursor; cursor = doc().parent_of(*cursor)) {
      if (++depth > 128) return {false, "Collapse: hierarchy exceeds the 128-level command budget"};
      if (doc().physics.rigid_body(*cursor) || doc().physics.rope(*cursor) || doc().physics.physics_bake(*cursor) || doc().attachments.attachment_tag(*cursor))
        return {false, "Collapse: physics or attachment-driven transforms are unsupported"};
    }
    const auto* children = doc().children_of(id);
    // Inputs need not be curves: validate the captured output after the owning
    // operation has consumed images, points, fields or referenced geometry.
    const bool inputs = procedural_input || is_releasable_modifier(id);
    if (children) for (const auto& child : *children) pending.push_back({child, inputs});
  }
  for (const auto& root : roots) {
    if (const auto parent = doc().parent_of(root); parent && doc().find_instance(*parent))
      return {false, "Collapse: an Instance cannot own the replacement curve hierarchy"};
    const auto* generate = doc().find_generate_modifier(root);
    const bool standalone = generate && (is_growth_kind(generate->kind) ||
        clones_child_sources(generate->kind) || generate->kind == GenerateModifierKind::packing ||
        generate->kind == GenerateModifierKind::circle_packing || generate->kind == GenerateModifierKind::halftone ||
        generate->kind == GenerateModifierKind::puzzle ||
        generate->kind == GenerateModifierKind::speed_lines || generate->kind == GenerateModifierKind::repeat ||
        generate->kind == GenerateModifierKind::repeat_step ||
        generate->kind == GenerateModifierKind::image_trace || generate->kind == GenerateModifierKind::point_loom ||
        generate->kind == GenerateModifierKind::maze || generate->kind == GenerateModifierKind::maze_solution ||
        generate->kind == GenerateModifierKind::morph || generate->kind == GenerateModifierKind::trail ||
        generate->kind == GenerateModifierKind::knife || generate->kind == GenerateModifierKind::cross_cut);
    if (doc().children_of(root)->empty() && (doc().find_bend(root) || (generate && !standalone)))
      return {false, "Collapse: empty local modifier has no subtree geometry; its parent is not consumed"};
  }
  return {true, {}};
}

ActionResult HierarchyFamily::replace_collapsed_branches(std::vector<CollapsedBranch> branches) {
  std::vector<Uuid> roots;
  for (const auto& branch : branches) roots.push_back(branch.root);
  if (const auto eligible = collapse_eligibility(roots); !eligible.ok) return eligible;
  if (doc().hierarchy_roots(roots).size() != roots.size())
    return {false, "Collapse: replacement roots must be unique and non-overlapping"};
  Document candidate = doc();
  std::unordered_set<std::string> removed;
  std::vector<Uuid> affected = roots;
  for (const auto& root : roots) {
    std::vector<Uuid> pending{root};
    while (!pending.empty()) {
      const auto id = pending.back(); pending.pop_back();
      removed.insert(id.text());
      const auto* children = doc().children_of(id);
      if (children) pending.insert(pending.end(), children->begin(), children->end());
    }
    for (auto parent = doc().parent_of(root); parent; parent = doc().parent_of(*parent)) affected.push_back(*parent);
  }
  // Retaining a source object ID does not retain its anchor/segment IDs.
  // finite() validates correspondence syntax, not membership in the new paths.
  for (const auto& blend : doc().blends_) {
    if (removed.contains(blend.id.text()) ||
        (!blend.start_anchor_a && !blend.start_anchor_b && blend.segment_pairs.empty())) continue;
    if ((blend.source_a && removed.contains(blend.source_a->text())) ||
        (blend.source_b && removed.contains(blend.source_b->text())))
      return {false, "Collapse: a surviving Blend has anchor/segment correspondence on replaced source topology"};
  }
  const auto root_survives = [&](const Uuid& id) {
    return std::ranges::find(roots, id) != roots.end();
  };
  // Unlike erase_nodes, replacement must not clear references or repair unrelated
  // owners. Validate the final graph instead; retained root IDs stay live.
  const auto erase = [&](auto& values) {
    const auto gone = [&](const auto& value) { return removed.contains(value.id.text()); };
    if constexpr (requires { values.values(); }) candidate.erase_where(values, gone);
    else std::erase_if(values, gone);
  };
  erase(candidate.primitives_); erase(candidate.paths_);
  erase(candidate.groups_); erase(candidate.bends_); erase(candidate.generate_modifiers_);
  erase(candidate.booleans_); erase(candidate.blends_); erase(candidate.images_);
  erase(candidate.texts_); erase(candidate.instances_); erase(candidate.point_generators_);
  erase(candidate.point_clouds_); erase(candidate.effectors_); erase(candidate.fields_);
  std::unordered_set<std::string> definitions;
  for (const auto& tag : candidate.style_tags_)
    if (removed.contains(tag.owner.text())) definitions.insert(tag.definition.text());
  candidate.erase_where(candidate.appearances_, [&](const auto& value) { return removed.contains(value.owner.text()); });
  candidate.style_tags_.erase_if([&](const auto& value) { return removed.contains(value.owner.text()); });
  candidate.style_definitions_.erase_if([&](const auto& value) {
    return definitions.contains(value.id.text()) && std::ranges::none_of(candidate.style_tags_,
        [&](const auto& tag) { return tag.definition == value.id; });
  });
  // A collapsed catcher is no longer a Null: its plane (and plane.* tracks) go.
  candidate.planes_.erase_if([&](const auto& value) { return removed.contains(value.owner.text()); });
  candidate.area_lights_.erase_if([&](const auto& value) { return removed.contains(value.owner.text()); });
  candidate.layers_3d_.erase_if([&](const auto& value) { return removed.contains(value.owner.text()); });
  // A surviving root keeps its constraint tags; references to collapsed nodes clear.
  candidate.object_constraints.erase_references(
      [&](const Uuid& id) { return removed.contains(id.text()) && !root_survives(id); });
  candidate.custom_properties.erase_references(
      [&](const Uuid& id) { return removed.contains(id.text()) && !root_survives(id); });
  candidate.characters.erase_references(
      [&](const Uuid& id) { return removed.contains(id.text()) && !root_survives(id); });
  // A surviving root keeps its solid tag (and solid.* tracks); descendants' go.
  candidate.solids_.erase_if([&](const auto& value) {
    return removed.contains(value.owner.text()) && !root_survives(value.owner);
  });
  std::erase_if(candidate.mutable_animation_tracks(), [&](const auto& track) {
    if (removed.contains(track.owner.text()))
      return !root_survives(track.owner) || !(track.property.starts_with("transform.") ||
          constraint_tag_property(track.property) ||
          (track.property.starts_with(kSolidPrefix) && candidate.solids.solid(track.owner) != nullptr));
    return definitions.contains(track.owner.text()) && !candidate.appearance.find_style_definition(track.owner);
  });
  std::size_t curve_count{}, anchor_count{};
  const bool traces_only = std::ranges::all_of(roots, [&](const auto& id) {
    const auto* generator = doc().find_generate_modifier(id);
    return generator && generator->kind == GenerateModifierKind::image_trace;
  });
  const std::size_t curve_budget = traces_only ? 65536 : 4096;
  for (auto& branch : branches) {
    if (branch.curves.empty() && !branch.point_cloud) return {false, "Collapse: subtree has no editable result"};
    if (branch.point_cloud && !doc().find_point_generator(branch.root))
      return {false, "Collapse: point output requires a Point Generator root"};
    auto common = *doc().object_of(branch.root);
    common.children.clear();
    common.enabled = true;
    common.visibility = branch.visibility;
    common.opacity = branch.opacity;
    common.blend_mode = branch.blend_mode;
    const bool single = !branch.point_cloud && branch.curves.size() == 1 &&
        affine_from(branch.curves.front().path.transform) == AffineTransform{} &&
        branch.blend_mode != BlendMode::pass_through;
    std::vector<Uuid> curve_ids;
    for (std::size_t index = 0; index < branch.curves.size(); ++index) {
      auto& curve = branch.curves[index];
      if (++curve_count > curve_budget) return {false, "Collapse: result exceeds the curve command budget"};
      for (const auto& contour : curve.path.contours) anchor_count += contour.anchors.size();
      if (anchor_count > 1000000) return {false, "Collapse: result exceeds the 1000000-anchor command budget"};
      if (curve.appearance.empty() || !detail::assign_point_ids(curve.path) ||
          !valid_path_intent(curve.path))
        return {false, "Collapse: invalid editable curve or appearance"};
      for (const auto& entry : curve.appearance)
        if (!valid_appearance_entry(entry)) return {false, "Collapse: invalid sampled appearance"};
      if (single) {
        static_cast<VectoObjectIntent&>(curve.path) = common;
      } else {
        // Payload identity and hierarchy are not trusted to overwrite other nodes.
        curve.path.id = make_uuid_v7();
        if (curve.parent_curve && *curve.parent_curve >= index)
          return {false, "Collapse: invalid curve parent order"};
        curve.path.parent = curve.parent_curve ? curve_ids[*curve.parent_curve] : branch.root;
        curve.path.children.clear();
        if (curve.parent_curve) std::ranges::find(candidate.paths_, *curve.path.parent,
            &PathIntent::id)->children.push_back(curve.path.id);
        else common.children.push_back(curve.path.id);
      }
      curve_ids.push_back(curve.path.id);
      candidate.append(candidate.appearances_, {curve.path.id, std::move(curve.appearance), {}});
      candidate.append(candidate.paths_, std::move(curve.path));
    }
    if (branch.point_cloud) {
      auto cloud = std::move(*branch.point_cloud);
      static_cast<VectoObjectIntent&>(cloud) = std::move(common);
      cloud.effectors.clear();
      candidate.append(candidate.point_clouds_, std::move(cloud));
    } else if (!single) {
      GroupIntent group;
      static_cast<VectoObjectIntent&>(group) = std::move(common);
      candidate.append(candidate.groups_, std::move(group));
    }
  }
  // Deformer guides are optional and not covered by finite()'s general graph
  // validation. Keep surviving guide IDs/type contracts rather than clearing them.
  for (const auto& bend : candidate.bends_)
    for (const auto& guide : {bend.spline, bend.rail})
      if (guide && removed.contains(guide->text()) && !candidate.find_path(*guide))
        return {false, "Collapse: a surviving deformer references a removed or non-Path guide"};
  const auto references_survive = [&](const auto& owners) {
    for (const auto& owner : owners) {
      for (const auto& reference : {owner.cloner_area_reference, owner.cloner_path_reference,
                                   owner.cloner_point_cloud_reference})
        if (reference && removed.contains(reference->text()) && !root_survives(*reference)) return false;
      if (owner.cloner_path_reference && removed.contains(owner.cloner_path_reference->text()) &&
          !candidate.find_path(*owner.cloner_path_reference)) return false;
    }
    return true;
  };
  if (!references_survive(candidate.generate_modifiers_) || !references_survive(candidate.point_generators_))
    return {false, "Collapse: a surviving generator references removed geometry or a non-Path result"};
  candidate.mark_changed(std::move(affected), true);
  candidate.physics_bakes_ = doc().physics_bakes_; // unrelated bake intent is outside this command
  if (!candidate.finite())
    return {false, "Collapse: replacement would invalidate a surviving reference, hierarchy or property"};
  doc() = std::move(candidate);
  return {true, {}};
}
} // namespace vecto::core
