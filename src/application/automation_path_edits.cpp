#include "vecto/core/automation_paths.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/spline_3d.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

// API-011: the Node/Pen tool's anchor commands, Convert/Merge/Split/Restore and the Shape Builder
// commit over explicit owner-qualified IDs (docs/slices/API-011-paths.md). The owner of an anchor
// command is a Curve or a 3D Spline (docs/features/splines-3d.md): both share the point commands.
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
bool finite(Point value) { return std::isfinite(value.x) && std::isfinite(value.y); }
bool finite(SpatialPoint value) {
  return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}
bool owner_kind(PathEditKind kind) {
  return kind == PathEditKind::move || kind == PathEditKind::node || kind == PathEditKind::insert ||
         kind == PathEditKind::contour || kind == PathEditKind::select || kind == PathEditKind::key ||
         kind == PathEditKind::move_3d;
}
const PathContourIntent* contour_of(const PathIntent& path, const std::string& id) {
  const auto found = std::ranges::find_if(path.contours, [&](const PathContourIntent& c) { return c.id.text() == id; });
  return found == path.contours.end() ? nullptr : &*found;
}
const PathAnchorIntent* anchor_of(const PathContourIntent& contour, const std::string& id) {
  const auto found = std::ranges::find_if(contour.anchors, [&](const PathAnchorIntent& a) { return a.id.text() == id; });
  return found == contour.anchors.end() ? nullptr : &*found;
}
// An owner-qualified anchor of the displayed path.
Refusal locate(const PathIntent& path, const std::string& contour_id, const std::string& anchor_id,
               const PathContourIntent*& contour, const PathAnchorIntent*& anchor) {
  contour = contour_of(path, contour_id);
  if (!contour) return LifecycleRefusal{"unknown_contour", "The Curve has no contour " + contour_id};
  anchor = anchor_of(*contour, anchor_id);
  if (!anchor) return LifecycleRefusal{"unknown_anchor", "The contour has no anchor " + anchor_id};
  return std::nullopt;
}
std::optional<Point> handle_end(const PathAnchorIntent& anchor, PathComponent component) {
  const auto& handle = component == PathComponent::incoming_handle ? anchor.incoming : anchor.outgoing;
  if (!handle) return std::nullopt;
  return Point{anchor.position.x + handle->x, anchor.position.y + handle->y};
}
// Where a 3D Spline point or handle end is shown, in the spline's local 3D space.
SpatialPoint shown_point_3d(const Spline3DIntent& spline, const PathAnchorIntent& anchor, PathComponent component) {
  const auto points = spline_3d_anchor_points(spline, anchor);
  if (component == PathComponent::incoming_handle) return points.incoming;
  if (component == PathComponent::outgoing_handle) return points.outgoing;
  return points.position;
}
}  // namespace

PathEditReceipt AutomationCommands::edit_paths(const AutomationState& expected, const PathEditRequest& request) {
  auto& session = editor_.session_;
  PathEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  const auto resolve = [&](const std::string& text) -> std::optional<Uuid> {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { receipt.refused.push_back({text, {}, "not_found"}); return std::nullopt; }
    if (std::ranges::find(ids, found->second) != ids.end()) { receipt.refused.push_back({text, {}, "duplicate"}); return std::nullopt; }
    ids.push_back(found->second);
    return found->second;
  };
  const auto refuse = [&](const Uuid& id, const char* code) { receipt.refused.push_back({std::string(id.text()), {}, code}); };
  const auto refused = [&] {
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  };
  const auto kind = request.kind;

  // Explicit targets: one Curve or 3D Spline owner, or the targets of a selection command.
  const PathIntent* shown{};
  const Spline3DIntent* shown_spline{};  // move_3d: the displayed 3D Spline
  if (owner_kind(kind)) {
    if (request.anchors.size() > kPathAnchors || request.moves.size() > kPathAnchors ||
        request.moves_3d.size() > kPathAnchors)
      return finish(LifecycleRefusal{"limit_exceeded", "At most 64 anchors or moves per call"});
    if (const auto owner = resolve(request.owner)) {
      // Local 3D moves need a 3D Spline; the shared point commands take either curve kind.
      const bool applicable = kind == PathEditKind::move_3d ? document.splines_3d.find(*owner) != nullptr
                                                            : find_curve(document, *owner) != nullptr;
      if (!applicable) refuse(*owner, "not_applicable");
      else if (document.effective_lock(*owner, kind == PathEditKind::select ? LockScope::selection : LockScope::transform))
        refuse(*owner, "locked");
    }
    if (!receipt.refused.empty()) return refused();
    const auto& evaluated = editor_.session.evaluated_document();
    shown = find_curve(evaluated, ids.front());  // what the tools edit from
    if (!shown) return finish(LifecycleRefusal{"operation_failed", "The Curve is not evaluated"});
    if (kind == PathEditKind::move_3d) {
      shown_spline = evaluated.splines_3d.find(ids.front());
      if (!shown_spline) return finish(LifecycleRefusal{"operation_failed", "The 3D Spline is not evaluated"});
    }
  } else {
    const std::size_t limit = kind == PathEditKind::shape_builder ? kMaxShapeBuilderOperands
                              : kind == PathEditKind::restore     ? 1 : kPathTargets;
    const std::size_t least = kind == PathEditKind::merge ? 2 : 1;
    if (request.targets.size() < least || request.targets.size() > limit)
      return finish(LifecycleRefusal{"limit_exceeded", "Name " + std::to_string(least) + " to " + std::to_string(limit) + " targets"});
    for (const auto& text : request.targets)
      if (const auto id = resolve(text)) {
        if (kind == PathEditKind::restore && !document.find_path(*id)) refuse(*id, "not_applicable");
        else if (document.effective_lock(*id, LockScope::selection)) refuse(*id, "locked");
      }
    if (!receipt.refused.empty()) return refused();
  }

  const auto selection = session.selection;
  const auto components = session.path_components;
  const auto primary_component = session.primary_path_component;
  const auto history = session.history_revision;
  std::unordered_set<Uuid> before;  // nodes before commands that create nodes
  if (kind == PathEditKind::convert || kind == PathEditKind::merge || kind == PathEditKind::split ||
      kind == PathEditKind::shape_builder)
    for (const auto& id : document.visible_order()) before.insert(id);
  // The desktop command acts on the selection: the targets become its context (API-008's pattern).
  const auto context = [&](const std::vector<Uuid>& targets, const Uuid& primary) {
    session.selection.ordered = targets;
    session.selection.primary = primary;
    session.selection.range_anchor = primary;
    session.selection.view_nodes.clear();
  };
  const auto anchors = [&](std::vector<std::pair<Uuid, Uuid>>& out) -> Refusal {
    for (const auto& spec : request.anchors) {
      const PathContourIntent* contour{};
      const PathAnchorIntent* anchor{};
      if (auto refusal = locate(*shown, spec.contour, spec.anchor, contour, anchor)) return refusal;
      if (std::ranges::find(out, std::pair{contour->id, anchor->id}) != out.end()) return invalid("An anchor is listed twice");
      out.emplace_back(contour->id, anchor->id);
    }
    return std::nullopt;
  };

  ActionResult result{true, {}};
  switch (kind) {
    case PathEditKind::move: {
      if (request.moves.empty()) return finish(invalid("Name at least one move"));
      std::optional<AffineTransform> to_local;
      if (request.space == PathSpace::world) {
        const auto world = editor_.session.evaluated_document().world_matrix(ids.front());
        to_local = world ? inverse(*world) : std::nullopt;
        if (!to_local) return finish(LifecycleRefusal{"operation_failed", "The Curve has no invertible world matrix"});
      }
      std::vector<PathComponentMove> moves;
      bool changed{};
      for (const auto& spec : request.moves) {
        if (!finite(spec.position)) return finish(invalid("Positions must be finite"));
        const PathContourIntent* contour{};
        const PathAnchorIntent* anchor{};
        if (auto refusal = locate(*shown, spec.contour, spec.anchor, contour, anchor)) return finish(std::move(refusal));
        PathComponentMove move{{ids.front(), contour->id, anchor->id, spec.component},
                               to_local ? transform_point(*to_local, spec.position) : spec.position};
        if (std::ranges::any_of(moves, [&](const PathComponentMove& m) { return m.target == move.target; }))
          return finish(invalid("A component is moved twice"));
        changed = changed || (spec.component == PathComponent::anchor ? anchor->position != move.local_position
                                                                     : handle_end(*anchor, spec.component) != move.local_position);
        moves.push_back(move);
      }
      if (!changed) { receipt.committed = true; return finish(); }  // every component is already there
      context({ids.front()}, ids.front());
      result = editor_.session.begin_target_transaction(moves.size() > 1 ? "Move Path Anchors" : "Move Path Node", {ids.front()});
      if (result.ok) {
        result = editor_.paths.stream_path_components(moves, request.break_handles);
        if (result.ok) result = editor_.session.commit_transaction();
        else (void)editor_.session.cancel_transaction();
      }
      break;
    }
    case PathEditKind::node: {
      std::vector<std::pair<Uuid, Uuid>> nodes_to_edit;
      if (request.anchors.empty()) return finish(invalid("Name at least one anchor"));
      if (auto refusal = anchors(nodes_to_edit)) return finish(std::move(refusal));
      result = editor_.paths.edit_path_nodes(ids.front(), nodes_to_edit, request.action);
      break;
    }
    case PathEditKind::insert: {
      const auto* contour = contour_of(*shown, request.contour);
      if (!contour) return finish(LifecycleRefusal{"unknown_contour", "The Curve has no contour " + request.contour});
      const auto segment = std::ranges::find_if(contour->segments, [&](const Uuid& s) { return s.text() == request.segment; });
      if (segment == contour->segments.end())
        return finish(LifecycleRefusal{"unknown_segment", "The contour has no segment " + request.segment});
      if (!std::isfinite(request.parameter) || request.parameter <= 0.0 || request.parameter >= 1.0)
        return finish(invalid("parameter must be strictly between 0 and 1"));
      result = editor_.paths.insert_path_anchor(ids.front(), contour->id, *segment, request.parameter);
      if (result.ok && session.primary_path_component) receipt.created.push_back(session.primary_path_component->anchor);
      break;
    }
    case PathEditKind::contour: {
      const auto* contour = contour_of(*shown, request.contour);
      if (!contour) return finish(LifecycleRefusal{"unknown_contour", "The Curve has no contour " + request.contour});
      if (contour->closed == request.closed) { receipt.committed = true; return finish(); }
      result = request.closed ? editor_.paths.close_path_contour(ids.front(), contour->id)
                              : editor_.paths.open_path_contour(ids.front(), contour->id);
      break;
    }
    case PathEditKind::select: {
      std::vector<std::pair<Uuid, Uuid>> selected;
      if (auto refusal = anchors(selected)) return finish(std::move(refusal));
      std::vector<PathComponentRef> refs;
      for (const auto& [contour, anchor] : selected) refs.push_back({ids.front(), contour, anchor, PathComponent::anchor});
      context({ids.front()}, ids.front());
      result = editor_.paths.replace_path_selection(std::move(refs));
      break;
    }
    case PathEditKind::key: {
      std::vector<std::pair<Uuid, Uuid>> keyed;
      if (request.anchors.empty()) return finish(invalid("Name at least one anchor"));
      if (auto refusal = anchors(keyed)) return finish(std::move(refusal));
      if (request.key != ComponentKeyCommand::set && request.key != ComponentKeyCommand::clear_key &&
          request.key != ComponentKeyCommand::clear_track)
        return finish(invalid("Key commands are set, clear_key and clear_track"));
      // A 3D Spline point keys local Z alongside X and Y.
      const bool depth_channels = !request.corner_channels && document.splines_3d.find(ids.front()) != nullptr;
      std::vector<AnimationPropertyAddress> addresses;
      for (const auto& [contour, anchor] : keyed) {
        for (const auto field : kPathPointAnimationFields)
          if ((field == "corner_radius") == request.corner_channels)
            addresses.push_back({ids.front(), path_point_animation_property(anchor, field)});
        if (!depth_channels) continue;
        for (const auto field : kSpline3DPointAnimationFields)
          addresses.push_back({ids.front(), path_point_animation_property(anchor, field)});
      }
      result = editor_.timeline.component_animation_command(addresses, request.key);
      break;
    }
    case PathEditKind::move_3d: {
      if (request.moves_3d.empty()) return finish(invalid("Name at least one move"));
      std::vector<Spline3DPointMove> moves;
      bool changed{};
      for (const auto& spec : request.moves_3d) {
        if (!finite(spec.position)) return finish(invalid("Positions must be finite"));
        const PathContourIntent* contour{};
        const PathAnchorIntent* anchor{};
        if (auto refusal = locate(*shown, spec.contour, spec.anchor, contour, anchor)) return finish(std::move(refusal));
        const Spline3DPointMove move{{ids.front(), contour->id, anchor->id, spec.component}, spec.position};
        if (std::ranges::any_of(moves, [&](const Spline3DPointMove& m) { return m.target == move.target; }))
          return finish(invalid("A component is moved twice"));
        changed = changed || shown_point_3d(*shown_spline, *anchor, spec.component) != move.local_position;
        moves.push_back(move);
      }
      if (!changed) { receipt.committed = true; return finish(); }  // every component is already there
      context({ids.front()}, ids.front());
      // The canvas drag's transaction (product_canvas_spline_3d.cpp), over the explicit owner.
      result = editor_.session.begin_target_transaction("Move Points in 3D", {ids.front()});
      if (result.ok) {
        result = editor_.paths.stream_spline_3d_points(moves);
        if (result.ok) result = editor_.session.commit_transaction();
        else (void)editor_.session.cancel_transaction();
      }
      break;
    }
    case PathEditKind::convert:
      context(ids, ids.front());
      result = request.glyphs ? editor_.paths.convert_selection_glyphs_to_curves() : editor_.paths.convert_selection_to_curves();
      break;
    case PathEditKind::to_spline_3d:
      context(ids, ids.front());
      result = editor_.paths.convert_selection_to_spline_3d();
      break;
    case PathEditKind::flatten:
      context(ids, ids.front());
      result = editor_.paths.flatten_selection_to_paths(request.discard_depth);
      break;
    case PathEditKind::merge:
      context(ids, ids.back());  // joins into the last-selected curve
      result = editor_.paths.merge_selected_curves();
      break;
    case PathEditKind::split:
      context(ids, ids.front());
      result = editor_.paths.split_selected_curves();
      break;
    case PathEditKind::restore:
      context(ids, ids.front());
      result = editor_.paths.restore_path_shape();
      break;
    case PathEditKind::shape_builder: {
      if (request.regions.size() + request.points.size() == 0 ||
          request.regions.size() + request.points.size() > kMaxShapeBuilderGestureRegions)
        return finish(LifecycleRefusal{"limit_exceeded", "Pick 1 to 64 regions by key or point"});
      const auto prepared = prepare_shape_builder(document, editor_.evaluation_.evaluator().scene(), ids);
      if (!prepared.plan) return finish(LifecycleRefusal{"operation_failed", prepared.message});
      const auto& plan = *prepared.plan;
      if (!request.regions.empty() && request.revision != plan.document_revision)
        return finish(LifecycleRefusal{"stale_plan", "The sources changed since the regions were listed"});
      std::vector<ShapeBuilderRegion> picked;
      const auto pick = [&](const ShapeBuilderRegion* region) {
        if (region && std::ranges::find(picked, region->key, &ShapeBuilderRegion::key) == picked.end()) picked.push_back(*region);
      };
      for (const auto key : request.regions) {
        const auto found = std::ranges::find(plan.regions, key, &ShapeBuilderRegion::key);
        if (found == plan.regions.end()) return finish(LifecycleRefusal{"unknown_region", "The plan has no region " + std::to_string(key)});
        pick(&*found);
      }
      for (const auto& point : request.points) {
        if (!finite(point)) return finish(invalid("Points must be finite"));
        const auto* region = shape_builder_region_at_point(plan, point);
        if (!region) return finish(LifecycleRefusal{"unknown_region", "No region contains a point"});
        pick(region);
      }
      context(plan.selection, plan.primary);
      result = editor_.paths.commit_shape_builder(request.mode, picked, plan.document_revision);
      break;
    }
  }

  const bool recorded = session.history_revision != history;
  const bool select = kind == PathEditKind::select;
  if (!result.ok || (!recorded && !select)) {
    // A refused command, or one that changed nothing: the caller's selection stays.
    session.selection = selection;
    session.path_components = components;
    session.primary_path_component = primary_component;
    receipt.created.clear();
    if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
    receipt.committed = true;
    return finish();
  }
  if (session.selection != selection || session.path_components != components) ++session.selection_intent_generation;
  for (const auto& id : session.document.visible_order())
    if (!before.empty() && !before.contains(id)) receipt.created.push_back(id);
  receipt.committed = true;
  receipt.history_recorded = recorded;
  if (recorded) receipt.label = std::string(editor_.session.undo_label());
  receipt.message = result.message;
  receipt.selection = session.selection.ordered;
  receipt.components = session.path_components;
  return finish();
}

}  // namespace vecto::core
