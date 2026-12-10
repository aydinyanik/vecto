#include "vecto/core/automation_deformers.hpp"
#include "vecto/core/deformer_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

// API-009: deformers over explicit targets through the desktop's Reset Affects, Grid Warp knot,
// Noise remap and Envelope commands (docs/slices/API-009-deformers.md).
namespace vecto::core {
namespace {
using Nodes = std::unordered_map<std::string_view, Uuid>;
Nodes node_index(const Document& document) {
  Nodes nodes;  // existing nodes only, so untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}

std::vector<Uuid> resolve(const Nodes& nodes, std::span<const std::string> targets,
                          std::vector<PropertyTargetRefusal>& refused) {
  std::vector<Uuid> ids;
  for (const auto& text : targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { refused.push_back({text, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { refused.push_back({text, {}, "duplicate"}); continue; }
    ids.push_back(found->second);
  }
  return ids;
}

// Fields and Effectors under a modifier configure it; anything else is an input (hierarchy evaluator).
bool configures(const Document& document, const Uuid& id) {
  return document.find_field(id) || document.find_effector(id);
}
bool leaf_deformer(const Document& document, const Uuid& id) {
  const auto* bend = document.find_bend(id);
  return bend && std::ranges::all_of(bend->children, [&](const Uuid& child) { return configures(document, child); });
}
const std::vector<Uuid>* siblings(const Document& document, const Uuid& id) {
  if (const auto parent = document.parent_of(id)) return document.children_of(*parent);
  const auto* board = document.owning_artboard(id);
  return board ? &board->children : nullptr;
}

bool finite(const std::optional<Point>& value) { return !value || (std::isfinite(value->x) && std::isfinite(value->y)); }
bool finite(const std::optional<double>& value) { return !value || std::isfinite(*value); }
}  // namespace

DeformerDescribeResult AutomationCommands::describe_deformers(std::span<const std::string> targets) const {
  DeformerDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kDeformerEditTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Describe 1 to 64 targets"};
    return result;
  }
  const auto& document = editor_.session_.document;
  const auto ids = resolve(node_index(document), targets, result.refused);
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown targets; nothing was described"};
    return result;
  }
  for (const auto& id : ids) {
    DeformerDescription entry;
    entry.id = id;
    entry.enabled = document.enabled_of(id).value_or(true);
    if (const auto* bend = document.find_bend(id)) {
      entry.intent = *bend;
      entry.kind = "modifier.deformer." + std::string(deformer_kind_name(bend->kind));
      entry.parent = document.parent_of(id);
      for (const auto& child : bend->children) {
        if (configures(document, child)) continue;
        ++entry.input_count;
        if (entry.inputs.size() < kDeformerInputs) entry.inputs.push_back(child);
      }
      if (entry.input_count) {
        entry.scope = "children";
        entry.output_owner = id;
      } else {
        entry.scope = entry.parent ? "parent" : "artboard";
        entry.output_owner = entry.parent;
        if (const auto* chain = siblings(document, id))
          for (const auto& sibling : *chain) {
            if (!leaf_deformer(document, sibling)) continue;
            if (sibling == id) entry.index = entry.stack_count;
            ++entry.stack_count;
            if (entry.stack.size() < kDeformerStack) entry.stack.push_back(sibling);
          }
      }
    }
    result.targets.push_back(std::move(entry));
  }
  return result;
}

DeformerEditReceipt AutomationCommands::edit_deformers(const AutomationState& expected, const DeformerEditRequest& request) {
  auto& session = editor_.session_;
  DeformerEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto kind = request.kind;
  if (request.targets.empty() || request.targets.size() > kDeformerEditTargets)
    return finish(LifecycleRefusal{"limit_exceeded", "Edit 1 to 64 targets"});
  if (request.knots.size() > kDeformerKnotEdits || request.remap.size() > kDeformerRemapPoints)
    return finish(LifecycleRefusal{"limit_exceeded", "At most 256 knot edits and 64 remap points"});
  if (kind == DeformerEditKind::grid_warp_knots && (request.targets.size() != 1 || request.knots.empty()))
    return finish(LifecycleRefusal{"invalid_request", "Name exactly one Grid Warp and at least one knot edit"});
  if (kind == DeformerEditKind::noise_remap && request.remap.size() < 2)
    return finish(LifecycleRefusal{"invalid_request", "A Noise value remap needs at least two points"});
  if (kind == DeformerEditKind::envelope_reset_corner && request.component >= 8)
    return finish(LifecycleRefusal{"invalid_request", "Envelope corner components are 0 to 7"});
  for (const auto& knot : request.knots)
    if (!finite(knot.position) || !finite(knot.handle_u) || !finite(knot.handle_v))
      return finish(LifecycleRefusal{"invalid_request", "Knot coordinates must be finite"});
  for (const auto& point : request.remap)
    if (!finite(point.position) || !finite(point.value) || !finite(point.in_handle) || !finite(point.out_handle))
      return finish(LifecycleRefusal{"invalid_request", "Remap coordinates must be finite"});

  const auto& document = session.document;
  const auto ids = resolve(node_index(document), request.targets, receipt.refused);
  for (const auto& id : ids) {
    const auto* bend = document.find_bend(id);
    const bool applies = bend && (kind == DeformerEditKind::reset_targets ||
        (kind == DeformerEditKind::grid_warp_knots && bend->kind == DeformerKind::grid_warp) ||
        (kind == DeformerEditKind::noise_remap && bend->kind == DeformerKind::noise) ||
        ((kind == DeformerEditKind::envelope_coordinates || kind == DeformerEditKind::envelope_reset_corner) &&
         bend->kind == DeformerKind::envelope));
    if (!applies) receipt.refused.push_back({std::string(id.text()), {}, "not_applicable"});
    else if (document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::hierarchy))
      receipt.refused.push_back({std::string(id.text()), {}, "locked"});
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});

  // Knot and remap edits start from the displayed (current-frame) values, as the canvas and curve do.
  std::vector<GridWarpKnot> knots;
  std::vector<SplineProfilePoint> remap;
  if (kind == DeformerEditKind::grid_warp_knots) {
    const auto* warp = editor_.session.evaluated_document().find_bend(ids.front());
    if (!warp) return finish(LifecycleRefusal{"operation_failed", "The Grid Warp is not evaluated"});
    knots = warp->grid_knots;
    const auto identity = make_identity_grid_warp(warp->grid_columns, warp->grid_rows);
    for (const auto& edit : request.knots) {
      const auto found = std::ranges::find_if(knots, [&](const GridWarpKnot& knot) { return knot.id.text() == edit.id; });
      if (found == knots.end()) return finish(LifecycleRefusal{"unknown_knot", "The Grid Warp has no knot " + edit.id});
      if (edit.reset && found - knots.begin() < static_cast<std::ptrdiff_t>(identity.size())) {
        const auto id = found->id;
        *found = identity[static_cast<std::size_t>(found - knots.begin())];
        found->id = id;
      }
      if (edit.position) found->position = *edit.position;
      if (edit.handle_u) found->handle_u = *edit.handle_u;
      if (edit.handle_v) found->handle_v = *edit.handle_v;
      if (edit.linked) found->linked = *edit.linked;
    }
    // The command records a step even for unchanged knots; an unchanged request is a no-op here.
    if (knots == warp->grid_knots) { receipt.committed = true; return finish(); }
  } else if (kind == DeformerEditKind::noise_remap) {
    const auto* primary = editor_.session.evaluated_document().find_bend(ids.front());
    if (!primary) return finish(LifecycleRefusal{"operation_failed", "The Noise deformer is not evaluated"});
    for (const auto& point : request.remap) {
      SplineProfilePoint value;
      if (!point.id.empty()) {
        const auto found = std::ranges::find_if(primary->noise.remap,
            [&](const SplineProfilePoint& p) { return p.id.text() == point.id; });
        if (found == primary->noise.remap.end())
          return finish(LifecycleRefusal{"unknown_point", "The primary Noise remap has no point " + point.id});
        value = *found;
      } else if (!point.position || !point.value) {
        return finish(LifecycleRefusal{"invalid_request", "A new remap point needs position and value"});
      } else {
        value.id = make_uuid_v7();
      }
      if (point.position) value.position = *point.position;
      if (point.value) value.value = *point.value;
      if (point.in_handle) value.in_handle = *point.in_handle;
      if (point.out_handle) value.out_handle = *point.out_handle;
      if (point.linked) value.tangents_linked = *point.linked;
      remap.push_back(value);
    }
  }

  // Reset Affects and Envelope commands read the selection: the targets become their context.
  const auto selection = session.selection;
  const auto history = session.history_revision;
  const bool selects = kind == DeformerEditKind::reset_targets || kind == DeformerEditKind::envelope_coordinates ||
                       kind == DeformerEditKind::envelope_reset_corner;
  if (selects) {
    session.selection.ordered = ids;
    session.selection.primary = ids.front();
    session.selection.range_anchor = session.selection.primary;
    session.selection.view_nodes.clear();
  }
  ActionResult result;
  auto& deformers = editor_.deformers;
  switch (kind) {
    case DeformerEditKind::reset_targets: result = deformers.reset_deformer_targets(); break;
    case DeformerEditKind::grid_warp_knots: result = deformers.set_grid_warp_knots(ids.front(), std::move(knots)); break;
    case DeformerEditKind::noise_remap: result = deformers.set_noise_remaps(ids, remap, request.replace_values); break;
    case DeformerEditKind::envelope_coordinates: result = deformers.set_envelope_coordinate_mode(request.mode, receipt.kept); break;
    case DeformerEditKind::envelope_reset_corner: result = deformers.reset_envelope_corner(request.component); break;
  }
  const bool recorded = session.history_revision != history;
  if (!result.ok || !recorded) {
    // A refused command, or a no-op that changed nothing: the caller's selection stays.
    session.selection = selection;
    if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
    receipt.committed = true;
    return finish();
  }
  if (selects) ++session.selection_intent_generation;
  receipt.committed = receipt.history_recorded = true;
  receipt.label = std::string(editor_.session.undo_label());
  receipt.selection = session.selection.ordered;
  return finish();
}

}  // namespace vecto::core
