#include "vecto/core/object_constraint.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/field_parameter_targets.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/image_field_source.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "creation_dispatch.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "vecto/core/sampler_animation.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/gaussian_splat_intent.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }
#include "node_profile_animation_edit.inc"
#include "sampler_assignment_animation_edit.inc"
#include "field_layer_animation_edit.inc"
}

ActionResult FieldCommands::create_effector(EffectorKind kind, CreationMode mode) {
  if (!editor_.session_.document_open) return failure("cannot create in a closed document");
  if (editor_.session_.transaction || editor_.session_.text_edit) return failure("cannot create an Effector during an active edit");
  const auto before = editor_.snapshot(); Document candidate = editor_.session_.document;
  auto roots = candidate.hierarchy_roots(editor_.session_.selection.ordered);
  const auto* board = candidate.find_artboard(editor_.session_.active_artboard_id);
  if (!board) return failure("the active artboard no longer exists");
  const auto effector_generator = [&](const Uuid& root) {
    const auto* generator = candidate.find_generate_modifier(root);
    return candidate.point_source(root) || candidate.find_text(root) || candidate.find_blend(root) ||
        (generator && (clones_child_sources(generator->kind) ||
                       generator->kind == GenerateModifierKind::image_trace ||
                       generator->kind == GenerateModifierKind::halftone ||
                       generator->kind == GenerateModifierKind::speed_lines ||
                       generator->kind == GenerateModifierKind::repeat ||
                       generator->kind == GenerateModifierKind::connect_nearest));
  };
  // A plain click with Effector hosts selected (Cloner, Text, Blend, ...) creates the
  // Effector at the artboard root and adds it to each host's Effectors list.
  std::vector<Uuid> assignment_hosts;
  if (mode == CreationMode::selection_aware)
    for (const auto& root : roots)
      if (effector_generator(root) && !candidate.effective_lock(root, LockScope::full_branch))
        assignment_hosts.push_back(root);
  mode = creation_dispatch::resolve_mode(mode, !roots.empty(), CreationMode::normal);
  creation_dispatch::CreatedNodes nodes{
      creation_dispatch::primary_root(candidate, roots, editor_.session_.selection.primary)};
  const auto create = [&](HierarchyTarget target, TransformIntent transform = {}) {
    return candidate.create_effector(kind, target, transform);
  };
  if (mode == CreationMode::child) {
    for (const auto& root : roots) {
      if (!effector_generator(root) ||
          candidate.effective_lock(root, LockScope::hierarchy))
        return failure(
            "child Effectors require unlocked Text, Blend, Cloner, or Connect Nearest selections");
    }
  }
  const auto dispatched = creation_dispatch::dispatch(mode, roots, nodes, [&](Uuid& id) {
    TransformIntent transform; transform.position = {board->width * 0.5, board->height * 0.5};
    id = create({board->id, {}, board->children.size()}, transform);
    if (id.text().empty()) return failure("Effector creation target is invalid");
    for (const auto& host : assignment_hosts)
      if (!candidate.assign_effector(host, id))
        return failure("Effector creation and assignment failed atomically");
    return success();
  }, [&](const Uuid& root, Uuid& id) {
    const auto* children = candidate.children_of(root); const auto* owner = candidate.owning_artboard(root);
    if (!children || !owner) return failure("Effector host became unavailable");
    id = create({owner->id, root, children->size()});
    if (id.text().empty() || !candidate.assign_effector(root, id))
      return failure("Effector creation and assignment failed atomically");
    return success();
  }, [&](const Uuid& root, Uuid& id) {
    const auto* owner = candidate.owning_artboard(root); const auto parent = candidate.parent_of(root);
    const auto* siblings = parent ? candidate.children_of(*parent) : owner ? &owner->children : nullptr;
    if (!owner || !siblings) return failure("sibling target is unavailable");
    const auto found = std::ranges::find(*siblings, root);
    if (found == siblings->end()) return failure("sibling target is unavailable");
    const HierarchyTarget target{owner->id, parent, static_cast<std::size_t>(found - siblings->begin()) + 1};
    id = create(target); // Creation can relocate the parent that owns `siblings`.
    if (id.text().empty())
      return failure("sibling Effector creation failed atomically");
    return success();
  }, [&](Uuid& id) {
    for (const auto& root : roots)
      if (!candidate.find_field(root) || candidate.effective_lock(root, LockScope::hierarchy))
        return failure("an Effector parent can wrap only unlocked Fields");
    const auto* owner = candidate.owning_artboard(roots.front());
    if (!owner) return failure("selection has no owning artboard");
    std::optional<Uuid> parent = candidate.parent_of(roots.front());
    if (!std::ranges::all_of(roots, [&](const auto& root) { return candidate.parent_of(root) == parent; }))
      return failure("an Effector parent requires sibling Fields");
    const auto* siblings = parent ? candidate.children_of(*parent) : &owner->children;
    std::size_t insertion = siblings->size();
    for (const auto& root : roots) {
      const auto found = std::ranges::find(*siblings, root);
      insertion = std::min(insertion, static_cast<std::size_t>(found - siblings->begin()));
    }
    id = create({owner->id, parent, insertion}, roots.size() == 1
        ? *candidate.transform_of(roots.front()) : TransformIntent{});
    if (id.text().empty() || !editor_.hierarchy.stage_hierarchy_move(candidate, roots, {owner->id, id, 0}, true))
      return failure("Effector wrapping failed atomically");
    return success();
  });
  if (!dispatched.ok) return dispatched;
  const auto& created = nodes.ids;
  editor_.session_.document = std::move(candidate);
  (void)editor_.session.set_selection(created, nodes.derived_primary.value_or(created.front()), false);
  editor_.evaluate(); editor_.push_history("Create " + std::string(kind == EffectorKind::shader ? "Noise" : effector_kind_name(kind)) + " Effector", before);
  return success();
}

ActionResult FieldCommands::set_effector_assignments(
    const Uuid& generator, std::vector<EffectorAssignment> assignments) {
  if (!editor_.session_.document_open) return failure("cannot edit assignments in a closed document");
  if (editor_.session_.document.effective_lock(generator, LockScope::full_branch))
    return failure("assignment owner belongs to a locked branch");
  Document candidate = editor_.session_.document;
  bool changed{};
  if (const auto* cloud = candidate.find_point_cloud(generator)) {
    auto copy = *cloud; copy.effectors = std::move(assignments);
    changed = candidate.replace_point_cloud(generator, std::move(copy));
  } else if (const auto* points = candidate.find_point_generator(generator)) {
    auto copy = *points; copy.effectors = std::move(assignments);
    changed = candidate.replace_point_generator(generator, std::move(copy));
  } else if (const auto* text = candidate.find_text(generator)) {
    auto replacement = *text;
    replacement.effectors = std::move(assignments);
    changed = candidate.replace_text(generator, std::move(replacement));
  } else if (const auto* blend = candidate.find_blend(generator)) {
    auto replacement = *blend;
    replacement.effectors = std::move(assignments);
    changed = candidate.replace_blend(generator, std::move(replacement));
  } else if (const auto* source = candidate.find_generate_modifier(generator);
             source && (clones_child_sources(source->kind) || source->kind == GenerateModifierKind::image_trace || source->kind == GenerateModifierKind::halftone || source->kind == GenerateModifierKind::speed_lines ||
                        source->kind == GenerateModifierKind::repeat || source->kind == GenerateModifierKind::connect_nearest)) {
    auto replacement = *source;
    replacement.cloner_effectors = std::move(assignments);
    changed = candidate.replace_generate_modifier(generator,
                                                  std::move(replacement));
  }
  if (!changed || !candidate.finite())
    return failure("Effector assignment owner is not a valid generator");
  if (!stage_sampler_assignment_animation(candidate, editor_.session_.document, editor_.session.evaluated_document(), generator,
      editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation))
    return failure("Sampler strength edit rejected; retain animated assignments and check track locks");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Edit Effector assignments", before);
  return success();
}

ActionResult FieldCommands::set_field_assignments(
    const Uuid& owner, std::vector<FieldAssignment> assignments) {
  return set_field_layer_lists({{owner, std::move(assignments)}});
}

ActionResult FieldCommands::set_field_layer_lists(std::vector<std::pair<Uuid, std::vector<FieldAssignment>>> lists) {
  if (!editor_.session_.document_open) return failure("cannot edit assignments in a closed document");
  Document candidate = editor_.session_.document;
  for (auto& [owner, assignments] : lists) {
  if (!field_owner_editable(candidate, owner))
    return failure("assignment owner belongs to a locked branch");
  // A batch edit carries the primary tag's targets; rebind them to each tag.
  if (candidate.surface_materials.find_tag(owner))
    for (auto& layer : assignments)
      layer.target_properties = material_field_targets(candidate, owner, std::move(layer.target_properties));
  // A copy, so a refusal can still be explained below.
  const bool changed = candidate.set_field_layers(owner, assignments);
  // A graph Primitive node's source layers stay the Fields wired into it (MAT-012b).
  if (!changed) {
    if (const auto* node = graph_field_node(candidate, owner); node && !graph_node_field_layers_valid(*node, assignments))
      return failure("A node's Field layers must come from Fields wired into its Field sockets");
  }
  if (!changed || !stage_field_layer_animation(candidate, editor_.session_.document, editor_.session.evaluated_document(), owner,
      editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation)) return failure("Field layer edit failed atomically; retain keyed curve points and check values");
  }
  if (!candidate.finite()) return failure("Invalid Field layer list");
  if (candidate == editor_.session_.document) return success();
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  editor_.session_.document = std::move(candidate); editor_.evaluate();
  for (const auto& [owner, assignments] : lists)
    if(editor_.session_.document.physics.find_physics_force(owner)||editor_.session_.document.physics.find_physics_constraint(owner))editor_.timeline_.playing=false;
  if (before) editor_.push_history("Edit Field assignments", *before);
  return success();
}

#include "field_layer_object_drop.inc"

ActionResult FieldCommands::set_effector_profile(
    const Uuid& id, std::string_view profile,
    std::vector<SplineProfilePoint> points) {
  if(!editor_.session_.document_open || !editor_.session_.document.find_effector(id)) return failure("Profile owner is not an open Effector");
  Document candidate=editor_.session_.document;
  if(!prepare_node_profile_edit(candidate,editor_.session_.document,editor_.session.evaluated_document(),id,profile,points,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Profile edit rejected: retain animated points and key coupled handles; check owner locks");
  if(candidate==editor_.session_.document) return success();
  const auto before=editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  publish_component_edit(editor_.session_.document,std::move(candidate),{id}); editor_.evaluate();
  if(before) editor_.push_history("Edit Effector profile",*before);
  return success();
}

ActionResult FieldCommands::stream_effector_profile(
    const Uuid& id, std::string_view profile,
    std::vector<SplineProfilePoint> points) {
  if (!editor_.session_.transaction)
    return failure("Effector profile streaming requires an active transaction");
  return set_effector_profile(id,profile,std::move(points));
}

ActionResult FieldCommands::set_field_profile(
    const Uuid& id, std::string_view profile,
    std::vector<SplineProfilePoint> points) {
  if(!editor_.session_.document_open || !editor_.session_.document.find_field(id)) return failure("Profile owner is not an open Field");
  Document candidate=editor_.session_.document;
  if(!prepare_node_profile_edit(candidate,editor_.session_.document,editor_.session.evaluated_document(),id,profile,points,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Profile edit rejected: retain animated points and key coupled handles; check owner locks");
  if(candidate==editor_.session_.document) return success();
  const auto before=editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  publish_component_edit(editor_.session_.document,std::move(candidate),{id}); editor_.evaluate();
  if(before) editor_.push_history("Edit Field profile",*before);
  return success();
}

ActionResult FieldCommands::set_node_profiles(const std::vector<Uuid>& targets, std::string_view profile,
                                              const std::vector<SplineProfilePoint>& points, bool replace_values) {
  if (!editor_.session_.document_open || targets.empty()) return failure("Select a profile owner");
  const auto& displayed = editor_.session.evaluated_document();
  const auto* primary = node_profile(displayed, targets.front(), profile);
  if (!primary) return failure("Node profile is unavailable");
  const bool interior_defaults = points.size() == 3 &&
      (profile == "spirograph-radius" || profile == "sound-envelope");
  Document candidate = editor_.session_.document;
  for (const auto& owner : targets) {
    const auto* shown = node_profile(displayed, owner, profile);
    if (!shown) return failure("Selected curve is unavailable");
    const auto requested = corresponding_profile_edit(*primary, *shown, points, owner == targets.front(),
        replace_values, true, replace_values || interior_defaults);
    if (!requested) return failure(
        "Profile edits require corresponding points or an explicit default-profile replacement");
    if (!prepare_node_profile_edit(candidate, editor_.session_.document, displayed, owner, profile, *requested,
                                    editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation))
      return failure("Profile edit rejected: retain animated points and check values and owner locks");
  }
  if (candidate == editor_.session_.document) return success();
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  publish_component_edit(editor_.session_.document, std::move(candidate), targets); editor_.evaluate();
  if (before) editor_.push_history("Edit " + std::string(profile) + " curve", *before);
  return success();
}

ActionResult NodeGraphCommands::set_graph_profiles(const std::vector<AnimationPropertyAddress>& targets,
    const std::vector<SplineProfilePoint>& points, bool replace_values) {
  if (!editor_.session_.document_open || targets.empty()) return failure("Select a graph profile owner");
  const auto& displayed = editor_.session.evaluated_document();
  const auto* primary = graph_profile(displayed, targets.front().owner, targets.front().property);
  if (!primary) return failure("Graph profile is unavailable");
  Document candidate = editor_.session_.document;
  std::vector<Uuid> owners;
  for (std::size_t i = 0; i < targets.size(); ++i) {
    const auto& target = targets[i];
    const auto* shown = graph_profile(displayed, target.owner, target.property);
    if (!shown) return failure("Selected graph profile is unavailable");
    const auto requested = corresponding_profile_edit(*primary, *shown, points, i == 0, replace_values, true, replace_values);
    if (!requested || !prepare_node_profile_edit(candidate, editor_.session_.document, displayed, target.owner, target.property,
        *requested, editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation))
      return failure("Profile edit rejected: retain animated points and check correspondence, values and locks");
    if (std::ranges::find(owners, target.owner) == owners.end()) owners.push_back(target.owner);
  }
  if (candidate == editor_.session_.document) return success();
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  publish_component_edit(editor_.session_.document, std::move(candidate), owners); editor_.evaluate();
  if (before) editor_.push_history("Edit graph profile", *before);
  return success();
}

ActionResult FieldCommands::stream_field_profile(
    const Uuid& id, std::string_view profile,
    std::vector<SplineProfilePoint> points) {
  if (!editor_.session_.transaction)
    return failure("Field profile streaming requires an active transaction");
  return set_field_profile(id,profile,std::move(points));
}

ActionResult FieldCommands::create_field(FieldKind kind, CreationMode mode, std::vector<std::string> targets,
                                        std::vector<std::pair<Uuid, Uuid>> layer_parents, std::vector<Uuid> assignment_owners) {
  if (!editor_.session_.document_open) return failure("cannot create in a closed document");
  if (editor_.session_.transaction || editor_.session_.text_edit) return failure("cannot create a Field during an active edit");
  const auto before = editor_.snapshot(); Document candidate = editor_.session_.document;
  // A plain click with Effectors selected creates the Field at the artboard root and
  // adds it to each Effector's Fields list.
  if (mode == CreationMode::selection_aware && assignment_owners.empty())
    for (const auto& root : candidate.hierarchy_roots(editor_.session_.selection.ordered))
      if (candidate.find_effector(root) && field_owner_editable(candidate, root))
        assignment_owners.push_back(root);
  auto roots = assignment_owners.empty() ? candidate.hierarchy_roots(editor_.session_.selection.ordered) : assignment_owners;
  const auto* board = candidate.find_artboard(editor_.session_.active_artboard_id);
  if (!board) return failure("the active artboard no longer exists");
  mode = creation_dispatch::resolve_mode(mode, !roots.empty(), CreationMode::normal);
  if (!assignment_owners.empty()) {
    if (mode == CreationMode::child && std::ranges::none_of(assignment_owners,
        [&](const auto& owner) { return candidate.surface_materials.find_tag(owner) || field_effect_definition(candidate, owner).has_value(); }))
      roots = assignment_owners;
    else mode = CreationMode::normal;
  }
  creation_dispatch::CreatedNodes nodes{
      creation_dispatch::primary_root(candidate, roots, editor_.session_.selection.primary)};
  const auto create = [&](HierarchyTarget target, TransformIntent transform = {}) {
    const auto id = candidate.create_field(kind, target, transform);
    if (!id.text().empty() && (kind == FieldKind::image || kind == FieldKind::color_range ||
        (kind == FieldKind::depth_ai && editor_.session_.selection.primary && candidate.raster.find_image(*editor_.session_.selection.primary)) ||
        (kind == FieldKind::optical_flow && is_optical_flow_field_source(candidate, editor_.session_.selection.primary))) &&
        editor_.session_.selection.primary && is_image_field_source(candidate, *editor_.session_.selection.primary)) {
      auto field = *candidate.find_field(id); field.image_reference = editor_.session_.selection.primary;
      if (!candidate.replace_field(id, std::move(field))) return Uuid{};
    }
    // A Growth Field starts from the selection: an image is its Image Source, anything else a Source.
    if (!id.text().empty() && kind == FieldKind::growth && editor_.session_.selection.primary) {
      const auto& source = *editor_.session_.selection.primary;
      auto field = *candidate.find_field(id);
      if (is_image_field_source(candidate, source)) field.image_reference = source;
      else if (candidate.object_of(source) && candidate.transform_of(source)) field.growth_sources.push_back(source);
      if (!candidate.replace_field(id, std::move(field))) return Uuid{};
    }
    // Most FX parameters have no members: an Index Field made for one counts FX Group Repeat passes.
    const auto memberless_effect = [&](const Uuid& owner) {
      const auto effect = field_effect(candidate, owner);
      if (!effect) return false;
      const auto* entries = candidate.effects.effect_entries(effect->definition, effect->effect);
      const auto found = entries ? std::ranges::find(*entries, owner, &EffectEntry::id) : decltype(entries->end()){};
      return entries && found != entries->end() && !effect_has_members(found->type);
    };
    if (!id.text().empty() && kind == FieldKind::index && !assignment_owners.empty() &&
        std::ranges::all_of(assignment_owners, memberless_effect)) {
      auto field = *candidate.find_field(id); field.index_population = IndexFieldPopulation::repeat_iteration;
      if (!candidate.replace_field(id, std::move(field))) return Uuid{};
    }
    return id;
  };
  if (mode == CreationMode::child) {
    for (const auto& root : roots) {
      const auto* generate = candidate.find_generate_modifier(root);
      const auto* group = candidate.find_group(root);
      const auto* field = editor_.session.evaluated_document().find_field(root);
      const auto* primitive = candidate.find_primitive(root);
      const bool modifier = (field && (field->kind == FieldKind::time || field_accepts_parameter_inputs(field->kind))) ||
          (group && group->layout) || candidate.find_bend(root) ||
          (generate && generate->kind != GenerateModifierKind::cloner) ||
          (primitive && primitive->kind != PrimitiveKind::qr_code &&
           primitive->kind != PrimitiveKind::barcode);
      const auto* image = candidate.raster.find_image(root);
      const bool splat = image && image->splat;
      const bool layer_3d = candidate.layers_3d.find(root) != nullptr;
      const bool host = candidate.physics.find_physics_constraint(root) ||
          candidate.physics.find_physics_force(root) || candidate.find_effector(root) ||
          modifier || splat || layer_3d || candidate.find_text(root) ||  // Text: its own Fields list (9.6)
          (image && image_source_target(*image));  // Image Source (6.4)
      if (!host || candidate.effective_lock(root, LockScope::hierarchy))
        return failure("child Fields require an unlocked Time or spatial Field, Layout, Effector, modifier, "
                       "shape, Text, Image, Gaussian Splat or 3D Layer selection");
    }
  }
  const auto dispatched = creation_dispatch::dispatch(mode, roots, nodes, [&](Uuid& id) {
    TransformIntent transform; transform.position = {board->width * 0.5, board->height * 0.5};
    id = create({board->id, {}, board->children.size()}, transform);
    if (id.text().empty()) return failure("Field creation target is invalid");
    for (const auto& owner : assignment_owners) {
      if (!std::ranges::all_of(targets, [&](const auto& property) {
            return effect_owner_accepts_field(candidate, owner, kind, property); }))
        return failure("this Field kind cannot drive the chosen FX parameter");
      if (!field_owner_editable(candidate, owner) || !candidate.assign_field(owner, id))
        return failure("Field assignment failed");
      auto& layers = *mutable_field_layers(candidate, owner);
      if (!candidate.find_field(owner) || !targets.empty()) layers.back().target_properties = material_field_targets(candidate, owner, targets);
      if (candidate.find_field(owner) && layers.back().target_properties != std::vector<std::string>{"field.time.phase"}) layers.back().high = 1;
      if (const auto* host = candidate.find_field(owner)) apply_field_parameter_mode(*host, layers.back());
      for (const auto& [host, parent] : layer_parents) if (host == owner) layers.back().parent_id = parent;
    }
    return success();
  }, [&](const Uuid& root, Uuid& id) {
    const auto* owner = candidate.owning_artboard(root);
    if (!owner) return failure("Field host became unavailable");
    // A 3D Layer has no Field list of its own: the Field is only nested inside it.
    if (candidate.layers_3d.find(root)) {
      id = create({owner->id, root, candidate.children_of(root)->size()});
      return id.text().empty() ? failure("Field creation inside the 3D Layer failed") : success();
    }
    // A Gaussian Splat has no children: its Field goes right after it, in the same
    // 3D Layer space. The Field is centred on the capture and sized to its robust
    // bounds, because a default 200-unit Field would cover a 2 m capture entirely.
    if (const auto* image = candidate.raster.find_image(root); image && image->splat) {
      const auto parent = candidate.parent_of(root);
      const auto* siblings = parent ? candidate.children_of(*parent) : &owner->children;
      const auto found = siblings ? std::ranges::find(*siblings, root) : decltype(siblings->end()){};
      if (!siblings || found == siblings->end()) return failure("Gaussian Splat host became unavailable");
      const HierarchyTarget target{owner->id, parent, static_cast<std::size_t>(found - siblings->begin()) + 1};
      const auto& splat_transform = *candidate.transform_of(root);
      const auto& splat = *image->splat;
      // The splat's pivot is its robust-bounds centre, so its position is the capture centre.
      TransformIntent placement;
      placement.position = splat_transform.position;
      placement.rotation = splat_transform.rotation;
      placement.spatial.enabled = splat_transform.spatial.enabled;
      placement.spatial.position_z = splat_transform.spatial.position_z;
      placement.spatial.rotation_x = splat_transform.spatial.rotation_x;
      placement.spatial.rotation_y = splat_transform.spatial.rotation_y;
      const std::array<double, 3> scale{std::abs(splat_transform.scale.x), std::abs(splat_transform.scale.y),
                                        std::abs(splat_transform.spatial.scale_z)};
      std::array<double, 3> extent{};
      for (std::size_t axis = 0; axis < 3; ++axis)
        extent[axis] = (splat.robust_maximum[axis] - splat.robust_minimum[axis]) * scale[axis];
      id = create(target, placement);
      const auto* created = id.text().empty() ? nullptr : candidate.find_field(id);
      if (created && std::ranges::all_of(extent, [](double value) { return std::isfinite(value) && value > 0; })) {
        auto sized = *created;
        sized.size = {extent[0], extent[1]};
        sized.depth = extent[2];
        if (!candidate.replace_field(id, std::move(sized))) return failure("Field sizing failed atomically");
      }
    } else {
      const auto* children = candidate.children_of(root);
      if (!children) return failure("Field host became unavailable");
      id = create({owner->id, root, children->size()});
    }
    if (id.text().empty() || !candidate.assign_field(root, id))
      return failure("Field creation and assignment failed atomically");
    auto* layers = mutable_field_layers(candidate, root);
    if (!layers || layers->empty()) return failure("Field owner is unavailable");
    if (!candidate.find_field(root) || !targets.empty()) layers->back().target_properties = material_field_targets(candidate, root, targets);
    if (candidate.find_field(root) && layers->back().target_properties != std::vector<std::string>{"field.time.phase"}) layers->back().high = 1;
    if (const auto* host = candidate.find_field(root)) apply_field_parameter_mode(*host, layers->back());
    for (const auto& [owner_id, parent_id] : layer_parents) if (owner_id == root) {
      const auto* parent = find_field_layer(*layers, parent_id);
      if (!parent || parent->kind != FieldLayerKind::group) return failure("Field layer group is unavailable");
      layers->back().parent_id = parent_id;
    }
    return success();
  }, [&](const Uuid& root, Uuid& id) {
    const auto* owner = candidate.owning_artboard(root); const auto parent = candidate.parent_of(root);
    const auto* siblings = parent ? candidate.children_of(*parent) : owner ? &owner->children : nullptr;
    if (!owner || !siblings) return failure("sibling target is unavailable");
    const auto found = std::ranges::find(*siblings, root);
    if (found == siblings->end()) return failure("sibling target is unavailable");
    const HierarchyTarget target{owner->id, parent, static_cast<std::size_t>(found - siblings->begin()) + 1};
    id = create(target); // Creation can relocate the parent that owns `siblings`.
    if (id.text().empty())
      return failure("sibling Field creation failed atomically");
    return success();
  }, [&](Uuid& id) {
    for (const auto& root : roots)
      if (!candidate.find_field(root) || candidate.effective_lock(root, LockScope::hierarchy))
        return failure("a Field parent can wrap only unlocked Fields");
    const auto* owner = candidate.owning_artboard(roots.front());
    if (!owner) return failure("selection has no owning artboard");
    const auto parent = candidate.parent_of(roots.front());
    if (!std::ranges::all_of(roots, [&](const auto& root) { return candidate.parent_of(root) == parent; }))
      return failure("a Field parent requires sibling Fields");
    const auto* siblings = parent ? candidate.children_of(*parent) : &owner->children;
    std::size_t insertion = siblings->size();
    for (const auto& root : roots) {
      const auto found = std::ranges::find(*siblings, root);
      insertion = std::min(insertion, static_cast<std::size_t>(found - siblings->begin()));
    }
    id = create({owner->id, parent, insertion}, roots.size() == 1
        ? *candidate.transform_of(roots.front()) : TransformIntent{});
    if (id.text().empty() || !editor_.hierarchy.stage_hierarchy_move(candidate, roots, {owner->id, id, 0}, true))
      return failure("Field wrapping failed atomically");
    return success();
  });
  if (!dispatched.ok) return dispatched;
  const auto& created = nodes.ids;
  if (!candidate.finite()) return failure("Field targets are not supported by this owner");
  editor_.session_.document = std::move(candidate);
  (void)editor_.session.set_selection(created, nodes.derived_primary.value_or(created.front()), false);
  editor_.tools_.widget_mode = CanvasWidgetMode::parameter_widgets;
  editor_.evaluate(); editor_.push_history("Create " + std::string(field_kind_name(kind)) + " Field", before);
  return success();
}

}  // namespace vecto::core
