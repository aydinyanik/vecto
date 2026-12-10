#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/deformer_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "creation_dispatch.hpp"
#include "vecto/core/deformer_noise_profile_animation.hpp"
#include "vecto/core/grid_warp_animation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/reference_animation.hpp"

#include <algorithm>
#include <cctype>
#include <tuple>
#include <type_traits>
#include <utility>

namespace vecto::core {
namespace {
#include "profile_point_animation_edit.inc"

ActionResult success(std::string message = {}) {
  return {true, std::move(message)};
}
ActionResult failure(std::string message) {
  return {false, std::move(message)};
}

bool eligible_bend_host(const Document &document, const Uuid &id, DeformerKind kind) noexcept {
  return document.find_text(id) ||
         document.find_group(id) || document.find_bend(id) ||
         document.find_boolean(id) || document.find_primitive(id) ||
         document.find_path(id) || document.find_generate_modifier(id) ||
         (kind == DeformerKind::grid_snap && document.point_source(id)) ||
         document.find_instance(id);
}

bool descendant_or_self(const Document &document, Uuid node,
                        const Uuid &root) noexcept {
  while (true) {
    if (node == root)
      return true;
    const auto parent = document.parent_of(node);
    if (!parent)
      return false;
    node = *parent;
  }
}

std::optional<Rect> evaluated_bounds_for_roots(
    const Document &document, const RectangleEvaluator &evaluator,
    const std::vector<Uuid> &roots, AffineTransform world_to_frame) {
  Rect bounds;
  bool first = true;
  for (const auto &item : evaluator.scene().items) {
    const bool selected = std::ranges::any_of(roots, [&](const Uuid &root) {
      return descendant_or_self(document, item.owner, root) ||
             (!item.source.text().empty() &&
              descendant_or_self(document, item.source, root));
    });
    if (!selected)
      continue;
    const Rect item_bounds = transformed_bounds(
        item.local_bounds, compose(world_to_frame, item.world_matrix));
    bounds = first ? item_bounds : united(bounds, item_bounds);
    first = false;
  }
  return first ? std::nullopt : std::optional<Rect>{bounds};
}

std::pair<TransformIntent, Point>
fitted_bend_frame(const Document &document, const RectangleEvaluator &evaluator,
                  const std::vector<Uuid> &roots,
                  AffineTransform parent_world) {
  TransformIntent transform;
  Point size{320.0, 240.0};
  const auto parent_inverse = inverse(parent_world);
  if (parent_inverse) {
    const auto local_bounds =
        evaluated_bounds_for_roots(document, evaluator, roots, *parent_inverse);
    if (!local_bounds)
      return {transform, size};
    const Rect local = *local_bounds;
    transform.position = {local.x, local.y};
    size = {std::max(1.0, local.width), std::max(1.0, local.height)};
  }
  return {transform, size};
}

std::pair<TransformIntent, Point>
fitted_bend_frame_for_root(const Document &document,
                           const RectangleEvaluator &evaluator,
                           const Uuid &root) {
  const auto root_world = document.world_matrix(root);
  const auto root_inverse = root_world ? inverse(*root_world) : std::nullopt;
  const auto *root_transform = document.transform_of(root);
  if (!root_inverse || !root_transform)
    return {{}, {320.0, 240.0}};
  const auto local_bounds =
      evaluated_bounds_for_roots(document, evaluator, {root}, *root_inverse);
  if (!local_bounds)
    return {*root_transform, {320.0, 240.0}};
  const AffineTransform offset{
      1.0, 0.0, 0.0, 1.0, local_bounds->x, local_bounds->y};
  const auto transform =
      decompose(compose(affine_from(*root_transform), offset));
  return {transform.value_or(*root_transform),
          {std::max(1.0, local_bounds->width),
           std::max(1.0, local_bounds->height)}};
}

} // namespace

ActionResult CreationCommands::create_bend(CreationMode mode) {
  return create_deformer(DeformerKind::bend, mode);
}
ActionResult CreationCommands::create_wave(CreationMode mode) {
  return create_deformer(DeformerKind::wave, mode);
}
ActionResult CreationCommands::create_twist(CreationMode mode) {
  return create_deformer(DeformerKind::twist, mode);
}
ActionResult CreationCommands::create_taper(CreationMode mode) {
  return create_deformer(DeformerKind::taper, mode);
}
ActionResult CreationCommands::create_envelope(CreationMode mode) {
  return create_deformer(DeformerKind::envelope, mode);
}
ActionResult CreationCommands::create_perspective(CreationMode mode) {
  return create_deformer(DeformerKind::perspective, mode);
}
ActionResult CreationCommands::create_grid_warp(CreationMode mode) {
  return create_deformer(DeformerKind::grid_warp, mode);
}
ActionResult CreationCommands::create_noise(CreationMode mode) {
  return create_deformer(DeformerKind::noise, mode);
}
ActionResult CreationCommands::create_spline(CreationMode mode) {
  return create_deformer(DeformerKind::spline, mode);
}
ActionResult CreationCommands::create_curl(CreationMode mode) {
  return create_deformer(DeformerKind::curl, mode);
}
ActionResult CreationCommands::create_bulge_pinch(CreationMode mode) {
  return create_deformer(DeformerKind::bulge_pinch, mode);
}

ActionResult CreationCommands::create_deformer(DeformerKind kind, CreationMode mode) {
  const std::string kind_name{deformer_kind_name(kind)};
  if (!editor_.session_.document_open)
    return failure("cannot create in a closed document");
  if (editor_.session_.transaction || editor_.session_.text_edit)
    return failure("cannot create " + kind_name + " during an active edit");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  auto roots = candidate.hierarchy_roots(editor_.session_.selection.ordered);
  mode = creation_dispatch::resolve_mode(mode, !roots.empty(), CreationMode::parent);
  const auto *active = candidate.find_artboard(editor_.session_.active_artboard_id);
  if (!active)
    return failure("the active artboard no longer exists");
  creation_dispatch::CreatedNodes created{
      creation_dispatch::primary_root(candidate, roots, editor_.session_.selection.primary)};

  if (mode == CreationMode::child) {
    for (const auto &root : roots) {
      if (!eligible_bend_host(candidate, root, kind) ||
          candidate.effective_lock(root, LockScope::hierarchy)) {
        return failure("every selected node must be an unlocked geometry host");
      }
    }
  } else if (mode == CreationMode::sibling) {
    for (const auto &root : roots) {
      const auto parent = candidate.parent_of(root);
      if ((parent && !eligible_bend_host(candidate, *parent, kind)) ||
          candidate.effective_lock(root, LockScope::hierarchy) ||
          (parent && candidate.effective_lock(*parent, LockScope::hierarchy))) {
        return failure("sibling Bend requires every selected root to share a "
                       "deformable hierarchy");
      }
    }
  }
  const auto dispatched = creation_dispatch::dispatch(
      mode, roots, created,
      [&](Uuid &id) {
        TransformIntent transform;
        id = candidate.create_deformer(
            kind, {active->id, std::nullopt, active->children.size()},
            transform, {active->width, active->height});
        return id.text().empty() ? failure("root Bend creation target is invalid")
                                : success();
      },
      [&](const Uuid &root, Uuid &id) {
        const auto *board = candidate.owning_artboard(root);
        const auto *children = candidate.children_of(root);
        if (!board || !children)
          return failure("selected Bend host became unavailable");
        const auto host_world = candidate.world_matrix(root);
        if (!host_world)
          return failure("selected Bend host transform became unavailable");
        const auto [transform, size] =
            fitted_bend_frame(candidate, editor_.evaluation_.evaluator(), {root}, *host_world);
        id = candidate.create_deformer(
            kind, {board->id, root, children->size()}, transform, size);
        return id.text().empty()
                   ? failure("child Bend creation failed atomically")
                   : success();
      },
      [&](const Uuid &root, Uuid &id) {
        const auto parent = candidate.parent_of(root);
        const auto *board = candidate.owning_artboard(root);
        const auto *siblings = parent  ? candidate.children_of(*parent)
                               : board ? &board->children
                                       : nullptr;
        if (!board || !siblings) {
          return failure("sibling Bend target became unavailable");
        }
        const auto found = std::ranges::find(*siblings, root);
        if (found == siblings->end())
          return failure("sibling Bend target became unavailable");
        const auto index =
            static_cast<std::size_t>(found - siblings->begin()) + 1;
        const auto [transform, size] =
            fitted_bend_frame_for_root(candidate, editor_.evaluation_.evaluator(), root);
        id = candidate.create_deformer(kind, {board->id, parent, index},
                                       transform, size);
        return id.text().empty()
                   ? failure("sibling Bend creation failed atomically")
                   : success();
      },
      [&](Uuid &bend) {
        const auto *board = candidate.owning_artboard(roots.front());
        if (!board)
          return failure("selection has no owning artboard");
        for (const auto &root : roots) {
          const auto *owner = candidate.owning_artboard(root);
          if (!owner || owner->id != board->id) {
            return failure("a Bend wrapper cannot span artboards");
          }
          if (candidate.effective_lock(root, LockScope::hierarchy)) {
            return failure("hierarchy is locked");
          }
        }

        std::optional<Uuid> wrapper_parent;
        bool common_parent = true;
        const auto first_parent = candidate.parent_of(roots.front());
        for (const auto &root : roots)
          common_parent &= candidate.parent_of(root) == first_parent;
        if (common_parent)
          wrapper_parent = first_parent;
        const auto *siblings = wrapper_parent
                                   ? candidate.children_of(*wrapper_parent)
                                   : &board->children;
        std::size_t insertion = siblings ? siblings->size() : 0;
        if (siblings)
          for (const auto &root : roots) {
            const auto found = std::ranges::find(*siblings, root);
            if (found != siblings->end())
              insertion = std::min(
                  insertion,
                  static_cast<std::size_t>(found - siblings->begin()));
          }

        AffineTransform parent_world = affine_from(board->transform);
        if (wrapper_parent) {
          const auto resolved = candidate.world_matrix(*wrapper_parent);
          if (!resolved)
            return failure("Bend wrapper parent transform is unavailable");
          parent_world = *resolved;
        }
        TransformIntent wrapper;
        Point size{320.0, 240.0};
        if (roots.size() == 1 && common_parent) {
          std::tie(wrapper, size) =
              fitted_bend_frame_for_root(candidate, editor_.evaluation_.evaluator(), roots.front());
        } else {
          std::tie(wrapper, size) =
              fitted_bend_frame(candidate, editor_.evaluation_.evaluator(), roots, parent_world);
        }
        bend = candidate.create_deformer(
            kind, {board->id, wrapper_parent, insertion}, wrapper, size);
        if (bend.text().empty() ||
            !editor_.hierarchy.stage_hierarchy_move(candidate, roots, {board->id, bend, 0},
                                  true)) {
          return failure("Bend wrapper creation failed atomically");
        }
        return success();
      });
  if (!dispatched.ok)
    return dispatched;

  editor_.session_.document = std::move(candidate);
  creation_dispatch::select_created(editor_.session_.selection, created);
  editor_.tools_.widget_mode = CanvasWidgetMode::parameter_widgets;
  editor_.evaluate();
  std::string label = "Create " + kind_name;
  if (label.size() > 7)
    label[7] = static_cast<char>(std::toupper(label[7]));
  editor_.push_history(std::move(label), before);
  return success();
}

ActionResult DeformerCommands::resize_grid_warp(const Uuid &id, std::uint32_t columns,
                                                std::uint32_t rows) {
  const auto *source = editor_.session_.document.find_bend(id);
  if (!source || source->kind != DeformerKind::grid_warp)
    return failure("grid resize target is not a Grid Warp");
  if (columns < 2 || columns > 16 || rows < 2 || rows > 16)
    return failure("Grid Warp dimensions must be 2..16");
  const auto before = editor_.snapshot();
  auto value = *source;
  auto knots = make_identity_grid_warp(columns, rows);
  const auto overlap_columns = std::min(columns, value.grid_columns);
  const auto overlap_rows = std::min(rows, value.grid_rows);
  for (std::uint32_t row = 0; row < overlap_rows; ++row) {
    for (std::uint32_t column = 0; column < overlap_columns; ++column) {
      knots[static_cast<std::size_t>(row) * columns + column] =
          value.grid_knots[static_cast<std::size_t>(row) * value.grid_columns +
                           column];
    }
  }
  value.grid_columns = columns;
  value.grid_rows = rows;
  value.grid_knots = std::move(knots);
  if (!editor_.session_.document.replace_bend(id, std::move(value)))
    return failure("Grid Warp resize failed");
  editor_.evaluate();
  editor_.push_history("Resize Grid Warp", before);
  return success();
}

ActionResult DeformerCommands::set_grid_warp_knots(const Uuid &id,
                                                    std::vector<GridWarpKnot> knots) {
  const auto *source = editor_.session_.document.find_bend(id);
  const auto *shown = editor_.session.evaluated_document().find_bend(id);
  if (!source || !shown || source->kind != DeformerKind::grid_warp)
    return failure("knot edit target is not a Grid Warp");
  if (editor_.session_.document.effective_lock(id, LockScope::full_branch) ||
      editor_.session_.document.effective_lock(id, LockScope::hierarchy) || editor_.session_.document.effective_lock(id, LockScope::transform))
    return failure("Grid Warp is locked");
  if (knots.size() != source->grid_knots.size())
    return failure("Grid Warp knot count must match its dimensions");
  for (std::size_t index = 0; index < knots.size(); ++index) {
    if (knots[index].id != source->grid_knots[index].id)
      return failure("Grid Warp knot IDs and order are stable");
  }
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  auto value = *source;
  value.grid_knots = std::move(knots);
  if (!candidate.replace_bend(id, value))
    return failure("Grid Warp knot edit failed");
  std::vector<AnimationSample> keys;
  for (std::size_t index = 0; index < value.grid_knots.size(); ++index) {
    auto& knot = value.grid_knots[index];
    for (const auto field : kGridWarpAnimationFields) {
      const auto property = grid_warp_animation_property(knot.id, field);
      visit_grid_warp_knot_field(knot, field, [&](auto& requested) {
        using Value = std::decay_t<decltype(requested)>;
        Value base{}, displayed{};
        visit_grid_warp_knot_field(source->grid_knots[index], field, [&](const auto& v) {
          if constexpr (std::is_same_v<std::decay_t<decltype(v)>, Value>) base = v;
          return true;
        });
        visit_grid_warp_knot_field(shown->grid_knots[index], field, [&](const auto& v) {
          if constexpr (std::is_same_v<std::decay_t<decltype(v)>, Value>) displayed = v;
          return true;
        });
        const auto* track = editor_.session_.document.find_container_animation_track(id, property);
        if (requested == displayed) requested = base;
        else if (track ? track->enabled : editor_.timeline_.auto_key) {
          keys.push_back({{}, id, property, requested}); requested = base;
        }
        return true;
      });
    }
  }
  if (!candidate.replace_bend(id, std::move(value))) return failure("Grid Warp base restoration failed");
  for (const auto& key : keys)
    if (!candidate.upsert_animation_key(id, key.property, editor_.timeline_.current_frame, key.value,
        std::holds_alternative<bool>(key.value) ? AnimationInterpolation::step : editor_.timeline_.default_interpolation))
      return failure("Grid Warp animation edit rejected atomically");
  if (!candidate.finite()) return failure("Grid Warp animation edit is invalid");
  publish_component_edit(editor_.session_.document, std::move(candidate), {id});
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Edit Grid Warp", before);
  return success();
}

ActionResult DeformerCommands::stream_grid_warp_knot(const Uuid &id, std::size_t index,
                                                     Point normalized_position) {
  if (!editor_.session_.transaction)
    return failure("Grid Warp knot streaming requires an active transaction");
  if (!is_finite(normalized_position.x) || !is_finite(normalized_position.y))
    return failure("Grid Warp knot position must be finite");
  const auto *source = editor_.session.evaluated_document().find_bend(id);
  if (!source || source->kind != DeformerKind::grid_warp ||
      index >= source->grid_knots.size())
    return failure("Grid Warp knot target is unavailable");
  auto knots = source->grid_knots;
  knots[index].position = normalized_position;
  return set_grid_warp_knots(id, std::move(knots));
}

ActionResult DeformerCommands::stream_grid_warp_handle(const Uuid &id, std::size_t index,
                                                       bool vertical,
                                                       Point normalized_vector) {
  if (!editor_.session_.transaction)
    return failure("Grid Warp handle streaming requires an active transaction");
  if (!is_finite(normalized_vector.x) || !is_finite(normalized_vector.y))
    return failure("Grid Warp handle vector must be finite");
  const auto *source = editor_.session.evaluated_document().find_bend(id);
  if (!source || source->kind != DeformerKind::grid_warp ||
      index >= source->grid_knots.size())
    return failure("Grid Warp handle target is unavailable");
  auto knots = source->grid_knots;
  auto &knot = knots[index];
  (vertical ? knot.handle_v : knot.handle_u) = normalized_vector;
  knot.linked = true;
  return set_grid_warp_knots(id, std::move(knots));
}

ActionResult DeformerCommands::reset_deformer_targets() {
  if (editor_.session_.transaction) return failure("a separate edit transaction is already active");
  const auto targets = editor_.eligible_targets(kDeformerTargets, editor_.session_.selection.ordered);
  if (targets.empty()) return failure("Select a deformer before resetting Affects");
  Document candidate = editor_.session_.document;
  for (const auto& id : targets) {
    if (editor_.session_.document.effective_lock(id, LockScope::full_branch))
      return failure("A selected deformer belongs to a locked branch");
    const auto* source = editor_.session_.document.find_bend(id);
    if (!source) return failure("Deformer reset target disappeared");
    const auto value = default_deformer_targets(source->kind);
    const auto* track = editor_.session_.document.find_container_animation_track(id, kDeformerTargets);
    if (track ? track->enabled : editor_.timeline_.auto_key) {
      if (!animation_component_editable(candidate, {id, std::string(kDeformerTargets)}) ||
          !candidate.upsert_animation_key(id, std::string(kDeformerTargets), editor_.timeline_.current_frame,
              std::string(deformer_targets_name(value)), AnimationInterpolation::step))
        return failure("Deformer default is incompatible with retained routing keys");
    } else if (source->targets != value) {
      auto replacement = *source;
      replacement.targets = value;
      if (!candidate.replace_bend(id, std::move(replacement)))
        return failure("Deformer default is incompatible with retained routing keys");
    }
  }
  if (candidate == editor_.session_.document) return success();
  return editor_.structural_action("Reset Deformer Affects", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

ActionResult DeformerCommands::set_noise_remap(const Uuid &id,
                                               std::vector<SplineProfilePoint> remap) {
  return set_noise_remaps({id},remap);
}

ActionResult DeformerCommands::set_noise_remaps(const std::vector<Uuid>& ids,
    const std::vector<SplineProfilePoint>& remap,bool replace_values) {
  if(!editor_.session_.document_open) return failure("Cannot edit a closed document");
  const auto* primary=ids.empty() ? nullptr : editor_.session.evaluated_document().find_bend(ids.front());
  if(!primary || primary->kind!=DeformerKind::noise) return failure("Select Noise remap targets");
  Document candidate=editor_.session_.document;
  std::vector<AnimationSample> keys;
  std::vector<Uuid> owners;
  for(const auto& id:ids) {
    if(std::ranges::find(owners,id)!=owners.end()) continue;
    if(editor_.session_.document.effective_lock(id,LockScope::full_branch) || editor_.session_.document.effective_lock(id,LockScope::hierarchy))
      return failure("Profile owner is locked");
    const auto* source=editor_.session_.document.find_bend(id);
    const auto* shown=editor_.session.evaluated_document().find_bend(id);
    if(!source || !shown || source->kind!=DeformerKind::noise) return failure("Value-remap target is not a Noise deformer");
    auto mapped=corresponding_profile_edit(primary->noise.remap,shown->noise.remap,remap,id==ids.front(),replace_values,true);
    if(!mapped) return failure("Different Noise point counts support endpoint edits or an explicit two-endpoint reset only");
    auto value=*source; value.noise.remap=std::move(*mapped);
    if(!valid_deformer_intent(value)) return failure("Noise value remap is invalid");
    if(value!=*source && !candidate.replace_bend(id,std::move(value))) return failure("Noise value remap is invalid");
    auto& points=candidate.mutable_find<BendIntent>(id)->noise.remap;
    if(!stage_profile_point_animation(candidate,editor_.session_.document,id,points,source->noise.remap,shown->noise.remap,
        deformer_noise_profile_property,editor_.timeline_.auto_key,keys)) return failure("Noise remap edit rejected; retain animated point IDs");
    owners.push_back(id);
  }
  if(!candidate.finite()) return failure("Noise remap companions are incompatible with authored base values");
  for(const auto& key:keys)
    if(!candidate.upsert_animation_key(key.owner,key.property,editor_.timeline_.current_frame,key.value,editor_.timeline_.default_interpolation))
      return failure("Noise remap key rejected atomically");
  if(candidate==editor_.session_.document) return success();
  const auto before=editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluate();
  if(before) editor_.push_history("Edit Noise Value Remap",*before);
  return success();
}

ActionResult DeformerCommands::stream_noise_remap(const Uuid &id,
                                                  std::vector<SplineProfilePoint> remap) {
  if (!editor_.session_.transaction)
    return failure(
        "Noise value-remap streaming requires an active transaction");
  return set_noise_remap(id,std::move(remap));
}

ActionResult DeformerCommands::set_spline_references(const Uuid &id,
                                                     std::optional<Uuid> spline,
                                                     std::optional<Uuid> rail) {
  const auto *source = editor_.session_.document.find_bend(id);
  if (!source || source->kind != DeformerKind::spline)
    return failure("reference target is not a Spline deformer");
  if (!valid_procedural_reference(editor_.session_.document, id, ProceduralReferenceRule::path, optional_reference_value(spline)) ||
      !valid_procedural_reference(editor_.session_.document, id, ProceduralReferenceRule::path, optional_reference_value(rail)))
    return failure(
        "Spline and Rail references must identify independent evaluated curves");
  const auto before = editor_.snapshot();
  auto value = *source;
  value.spline = std::move(spline);
  value.rail = std::move(rail);
  if (!editor_.session_.document.replace_bend(id, std::move(value)))
    return failure("Spline reference edit failed");
  editor_.evaluate();
  editor_.push_history("Set Spline References", before);
  return success();
}

ActionResult HierarchyCommands::set_node_enabled(const Uuid &id, bool enabled) {
  return set_nodes_enabled({id}, enabled);
}

ActionResult HierarchyCommands::set_nodes_enabled(const std::vector<Uuid> &ids, bool enabled) {
  if (ids.empty() || std::ranges::any_of(ids, [&](const Uuid &id) { return !editor_.session_.document.enabled_of(id); }))
    return failure("enabled state target is not an Object Manager node");
  for (const auto& id : ids)
    if (auto refusal = selected_layer_channel_refusal(editor_.session_.document, id, kNodeEnabled); !refusal.empty())
      return failure(std::move(refusal));
  const auto &document = editor_.session_.document;
  {
    Document validation = document;
    if (!validation.set_node_enabled(ids, enabled) &&
        std::ranges::any_of(ids, [&](const Uuid &id) { return document.enabled_of(id) != enabled; }))
      return failure("bypass edit failed");
  }
  Document candidate = document;
  std::vector<Uuid> base_targets;
  for (const auto &id : ids) {
    const auto *track = document.find_container_animation_track(id, kNodeEnabled);
    const auto &current = track && track->enabled ? editor_.session.evaluated_document() : document;
    if (current.enabled_of(id) == enabled) continue;
    if (track ? track->enabled : editor_.timeline_.auto_key) {
      if (!candidate.upsert_animation_key(id, std::string(kNodeEnabled), editor_.timeline_.current_frame,
                                         enabled, AnimationInterpolation::step))
        return failure("Enabled key edit failed");
    } else {
      base_targets.push_back(id);
    }
  }
  if (!base_targets.empty() && !candidate.set_node_enabled(base_targets, enabled))
    return failure("bypass edit failed");
  if (candidate == document) return success();
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history(enabled ? "Enable Node" : "Bypass Node", before);
  return success();
}

} // namespace vecto::core
