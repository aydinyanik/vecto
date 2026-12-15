#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/interaction_trace.hpp"
#include "vecto/application/histogram.hpp"
#include "vecto/core/spline_3d.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/fx_bake.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/asset_library_edit.hpp"
#include "layout_editor.hpp"
#include "object_intent_edit.hpp"
#include "layer_3d_authoring.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/hierarchy_animation.hpp"
#include "vecto/core/material_object.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <unordered_set>
#include <unordered_map>

namespace vecto::core {
namespace {
ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }
bool contains(const std::vector<Uuid>& values, const Uuid& value) noexcept {
  return std::ranges::find(values, value) != values.end();
}
} // namespace

#include "hierarchy_animation_edit.inc"

ActionResult HierarchyCommands::move_selection(Point destination) {
  if (!is_finite(destination.x) || !is_finite(destination.y))
    return failure("move coordinates must be finite");
  return editor_.properties.set_properties({{std::string(kTransformPositionX), destination.x},
                         {std::string(kTransformPositionY), destination.y}},
                        "Move Selection");
}

ActionResult HierarchyCommands::move_hierarchy(const std::vector<Uuid> &ids,
                                               const HierarchyTarget &target) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("cannot move hierarchy in a closed document or during an active edit");
  Document candidate = editor_.session_.document;
  if (!stage_hierarchy_move(candidate, ids, target) || !candidate.finite())
    return failure("hierarchy move rejected without mutation");
  if (auto refusal = material_placement_refusal(editor_.session_.document, candidate); !refusal.empty())
    return failure(std::move(refusal));
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, ids);
  if (const auto result = Layer3DAuthoring(*this).apply(candidate, normalization); !result.ok) return result;
  // Nodes moved into a Drawing Layer become exposed drawings (cels).
  if (const auto result = editor_.drawing_layers.expose_new_drawings(candidate, editor_.session_.document); !result.ok) return result;
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = editor_.session_.document.hierarchy_roots(ids);
  editor_.repair_selection();
  editor_.evaluate();
  editor_.push_history("Move Hierarchy", before);
  return success();
}

ActionResult HierarchyCommands::finish_move_to_artboard(const Uuid& destination) {
  if(!editor_.session_.transaction) return failure("no move gesture is active");
  const auto* board=editor_.session_.document.find_artboard(destination);
  if(!board) return failure("drop artboard is unavailable");
  auto roots=editor_.session_.document.hierarchy_roots(editor_.session_.selection.ordered);
  std::erase_if(roots,[&](const Uuid& id) {
    const auto* owner=editor_.session_.document.owning_artboard(id);
    return !owner || owner->id==destination;
  });
  if(!roots.empty()) {
    auto candidate=editor_.session_.document;
    // The pointer already placed the artwork in canvas-world coordinates.
    if(!stage_hierarchy_move(candidate,roots,{destination,std::nullopt,board->children.size()},false,true) || !candidate.finite())
      return failure("cross-artboard drop rejected without mutation");
    if (auto refusal = material_placement_refusal(editor_.session_.document, candidate); !refusal.empty())
      return failure(std::move(refusal));
    const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, roots);
    if (const auto result = Layer3DAuthoring(*this).apply(candidate, normalization); !result.ok) return result;
    editor_.session_.document=std::move(candidate);
  }
  const auto result=editor_.session.commit_transaction();
  if(result.ok) (void)editor_.artboards.activate_artboard(destination);
  return result;
}

ActionResult HierarchyCommands::duplicate_hierarchy(const std::vector<Uuid> &ids,
                                                    const HierarchyTarget &target,
                                                    std::string label, bool link_audio_chains) {
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::string error;
  const auto created = candidate.hierarchy.duplicate_hierarchy(ids, target, &error, link_audio_chains);
  if (created.empty())
    return failure(error.empty() ? "hierarchy copy rejected without mutation" : std::move(error));
  if (auto refusal = material_placement_refusal(editor_.session_.document, candidate); !refusal.empty())
    return failure(std::move(refusal));
  editor_.drawing_layers.duplicate_rig_partners(candidate, editor_.session_.document.hierarchy_roots(ids), created);
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, created,
      Layer3DNormalizationPolicy::preserve_destination_slots, editor_.session_.document.hierarchy_roots(ids));
  if (const auto result = Layer3DAuthoring(*this).apply(candidate, normalization); !result.ok) return result;
  if (const auto result = editor_.drawing_layers.expose_new_drawings(candidate, editor_.session_.document); !result.ok) return result;
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = created;
  editor_.session_.selection.primary = created.back();
  editor_.session_.selection.range_anchor = editor_.session_.selection.primary;
  editor_.evaluation_.include_canvas_isolation_roots(created);
  editor_.evaluate();
  editor_.push_history(std::move(label), before);
  return success();
}

ActionResult HierarchyCommands::create_linked_instances(
    const std::vector<Uuid> &ids, const HierarchyTarget &target) {
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::string error;
  const auto created = candidate.hierarchy.create_linked_instances(ids, target, &error);
  if (created.empty())
    return failure(error.empty() ? "linked-instance creation rejected without mutation" : std::move(error));
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, created);
  if (const auto result = Layer3DAuthoring(*this).apply(candidate, normalization); !result.ok) return result;
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = created;
  editor_.session_.selection.primary = created.back();
  editor_.session_.selection.range_anchor = editor_.session_.selection.primary;
  editor_.evaluation_.include_canvas_isolation_roots(created);
  editor_.evaluate();
  editor_.push_history("Create Linked Instances", before);
  return success();
}

ActionResult HierarchyCommands::rename_selection(std::string name) {
  if (editor_.session_.selection.ordered.empty())
    return failure("rename requires a selection");
  return rename_nodes(editor_.session_.selection.ordered, std::move(name));
}

ActionResult HierarchyCommands::rename_nodes(const std::vector<Uuid>& ids, std::string name) {
  std::string error;
  const auto result = editor_.structural_action("Rename Selection", [&] {
    auto candidate = editor_.session_.document;
    for (const auto& id : ids) {
      if (!candidate.rename_node(id, name, &error)) return false;
    }
    editor_.session_.document = std::move(candidate);
    return !ids.empty();
  });
  return error.empty() ? result : ActionResult{false, std::move(error)};
}

ActionResult HierarchyCommands::set_selection_visibility(Visibility value) {
  return set_target_visibility(editor_.session_.selection.ordered, value);
}

ActionResult HierarchyCommands::set_target_visibility(const std::vector<Uuid>& ids, Visibility value) {
  for (const auto& id : ids)
    if (auto refusal = selected_layer_channel_refusal(editor_.session_.document, id, kNodeVisibility); !refusal.empty())
      return failure(std::move(refusal));
  return editor_.structural_action("Set Visibility", [&] {
    const auto& document = editor_.session_.document;
    Document candidate = document;
    std::vector<Uuid> base_targets;
    for (const auto& id : ids) {
      if (!document.visibility_of(id)) return false;
      const auto* track = document.find_container_animation_track(id, kNodeVisibility);
      const auto& current = track && track->enabled ? editor_.session.evaluated_document() : document;
      if (current.visibility_of(id) == value) continue;
      if ((track ? track->enabled : editor_.timeline_.auto_key) &&
          animatable_property_type(document, id, kNodeVisibility)) {
        if (!candidate.upsert_animation_key(id, std::string(kNodeVisibility), editor_.timeline_.current_frame,
                static_cast<std::int64_t>(value), AnimationInterpolation::step)) return false;
      } else {
        base_targets.push_back(id);
      }
    }
    if (!base_targets.empty() && !candidate.set_visibility(base_targets, value)) return false;
    if (candidate == document) return false;
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

ActionResult HierarchyCommands::set_selection_locks(LockScopes value) {
  return editor_.structural_action("Set Locks", [&] {
    return editor_.session_.document.set_locks(editor_.session_.selection.ordered, value);
  });
}

ActionResult HierarchyCommands::set_selection_lock(LockScope scope, bool enabled) {
  if (editor_.session_.selection.ordered.empty())
    return failure("lock edit requires a selection");
  LockScopes mask, value;
  mask.set(scope, true);
  value.set(scope, enabled);
  return set_target_locks(editor_.session_.selection.ordered, mask, value);
}

ActionResult HierarchyCommands::set_target_locks(const std::vector<Uuid>& ids, LockScopes mask, LockScopes value,
                                                 std::string label) {
  return editor_.structural_action(std::move(label), [&] {
    auto& document = editor_.session_.document;
    // Validate every target before changing any, so a rejection leaves nothing applied.
    if (ids.empty()) return false;
    for (const auto& id : ids)
      if (!document.contains_node(id)) return false;
    // Targets that already hold the requested locks are no-ops, not failures.
    bool changed = false;
    for (const auto &id : ids) {
      auto locks = document.locks_of(id).value_or(LockScopes{});
      locks.bits = static_cast<std::uint8_t>((locks.bits & ~mask.bits) | (value.bits & mask.bits));
      changed |= document.set_locks({id}, locks);
    }
    return changed;
  });
}

ActionResult PropertyCommands::transform_selection(const TransformIntent &delta,
                                                   bool independently) {
  if (editor_.session_.selection.ordered.empty())
    return failure("transform requires a selection");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  const auto targets = independently
                           ? editor_.session_.selection.ordered
                           : candidate.hierarchy_roots(editor_.session_.selection.ordered);
  for (const auto &id : targets) {
    if (candidate.effective_lock(id, LockScope::transform))
      return failure("transform is locked");
    const auto *old = candidate.transform_of(id);
    if (!old)
      return failure("transform target disappeared");
    const auto local =
        decompose(compose(affine_from(*old), affine_from(delta)), old->origin);
    if (!local)
      return failure("transform would require unsupported shear");
    // Objects without a transformable intent keep their previous no-op behavior.
    if (replace_object_transform(candidate, candidate, id,
            [&](TransformIntent& transform) { transform = *local; }) ==
        TransformReplace::rejected)
      return failure("transform failed");
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Transform Selection", before);
  return success();
}

ActionResult SessionCommands::undo() {
  if (!editor_.session_.document_open)
    return failure("cannot undo in a closed document");
  if (editor_.session_.transaction)
    return failure("commit or cancel the active transaction before undo");
  if (editor_.session_.undo.empty())
    return failure("nothing to undo");
  if (editor_.session_.undo.back().library_edit)  // SWATCH-003: refused when the library entry changed since.
    if (auto library = editor_.swatches.replay_library_edit(false); !library.ok) return library;
  if (editor_.session_.undo.back().asset_library_edit)
    if (auto library = editor_.session_.undo.back().asset_library_edit->replay(false); !library.ok) return library;
  std::optional<Document> rebased;
  const auto* before_document = editor_.rebased_history_document(editor_.session_.undo.back().before, rebased);
  if (const auto& pending = editor_.session_.undo.back(); pending.page_settings_artboard) {
    const auto* board = before_document->find_artboard(*pending.page_settings_artboard);
    if (!board || !editor_.session_.document.find_artboard(board->id)) return failure("artboard settings undo target is unavailable");
    (void)editor_.session_.document.apply_artboard_settings(*board, ResizeAnchor::center, false);
  }
  if (const auto& pending = editor_.session_.undo.back(); !pending.output_artboards.empty()) {
    for(const auto& id:pending.output_artboards)
      if(!before_document->find_artboard(id) || !editor_.session_.document.find_artboard(id))
        return failure("render settings undo target is unavailable");
    for(const auto& id:pending.output_artboards)
      (void)editor_.session_.document.set_output_preset(id,before_document->find_artboard(id)->output_preset);
  }
  auto entry = std::move(editor_.session_.undo.back());
  editor_.session_.undo.pop_back();
  if (entry.output_artboards.empty() && !entry.page_settings_artboard) {
    const auto changed = rebased ? std::nullopt : editor_.history_step_changes(entry, true);
    editor_.restore(entry.before, before_document, changed ? &*changed : nullptr);
  }
  editor_.session_.redo.push_back(std::move(entry));
  ++editor_.session_.history_revision;
  ++editor_.session_.undo_count;
  return success();
}

ActionResult SessionCommands::redo() {
  if (!editor_.session_.document_open)
    return failure("cannot redo in a closed document");
  if (editor_.session_.transaction)
    return failure("commit or cancel the active transaction before redo");
  if (editor_.session_.redo.empty())
    return failure("nothing to redo");
  if (editor_.session_.redo.back().library_edit)  // SWATCH-003: refused when the library entry changed since.
    if (auto library = editor_.swatches.replay_library_edit(true); !library.ok) return library;
  if (editor_.session_.redo.back().asset_library_edit)
    if (auto library = editor_.session_.redo.back().asset_library_edit->replay(true); !library.ok) return library;
  std::optional<Document> rebased;
  const auto* after_document = editor_.rebased_history_document(editor_.session_.redo.back().after, rebased);
  if (const auto& pending = editor_.session_.redo.back(); pending.page_settings_artboard) {
    const auto* board = after_document->find_artboard(*pending.page_settings_artboard);
    if (!board || !editor_.session_.document.find_artboard(board->id)) return failure("artboard settings redo target is unavailable");
    (void)editor_.session_.document.apply_artboard_settings(*board, ResizeAnchor::center, false);
  }
  if (const auto& pending = editor_.session_.redo.back(); !pending.output_artboards.empty()) {
    for(const auto& id:pending.output_artboards)
      if(!after_document->find_artboard(id) || !editor_.session_.document.find_artboard(id))
        return failure("render settings redo target is unavailable");
    for(const auto& id:pending.output_artboards)
      (void)editor_.session_.document.set_output_preset(id,after_document->find_artboard(id)->output_preset);
  }
  auto entry = std::move(editor_.session_.redo.back());
  editor_.session_.redo.pop_back();
  if (entry.output_artboards.empty() && !entry.page_settings_artboard) {
    const auto changed = rebased ? std::nullopt : editor_.history_step_changes(entry, false);
    editor_.restore(entry.after, after_document, changed ? &*changed : nullptr);
  }
  editor_.session_.undo.push_back(std::move(entry));
  ++editor_.session_.history_revision;
  ++editor_.session_.redo_count;
  return success();
}

ActionResult ToolCommands::activate_or_toggle_move_select() {
  const auto& selected = editor_.session_.selection.ordered;
  const bool masks = !selected.empty() && std::ranges::all_of(selected, [&](const Uuid& id) {
    return editor_.session_.document.masks.find(id) != nullptr;
  });
  if (!editor_.tools_.move_select_active)
    editor_.tools_.move_select_active = true;
  else if (masks)
    editor_.masks.set_mask_mode(!editor_.masks.mask_mode());  // Transform | Mask for selected Masks
  else
    editor_.tools_.widget_mode = editor_.tools_.widget_mode == CanvasWidgetMode::transform_box
                       ? CanvasWidgetMode::parameter_widgets
                       : CanvasWidgetMode::transform_box;
  return success();
}

Document EditorCore::document_for_save() const {
  auto portable = session_.document;
  retain_alembic_poses(portable, session.displayed_document());
  return portable;
}

ProjectSaveSnapshot SessionCommands::prepare_save() const {
  auto view = editor_.session_.view_settings;
  view.transparency_background = transparency_background();
  ProjectSaveSnapshot snapshot{editor_.document_for_save(), editor_.session_.document, std::move(view),
                               editor_.session_.document_session_generation};
  // Data Sources store what was last shown (data-sources.md 3.3): the runtime bytes.
  editor_.session_.data_tables.adopt_into(snapshot.document);
  editor_.session_.data_tables.adopt_into(snapshot.authored);
  return snapshot;
}
ActionResult SessionCommands::finish_save(const std::filesystem::path& path, const ProjectSaveSnapshot& snapshot) {
  if (snapshot.generation != editor_.session_.document_session_generation ||
      snapshot.authored.id() != editor_.session_.document.id())
    return failure("Project changed while saving; the snapshot was saved but the active project was not marked saved");
  editor_.session_.saved_document = snapshot.authored;
  // The saved bytes handles become the document's too, so it stays unmodified (3.3).
  for (const auto& source : snapshot.authored.data.sources())
    editor_.session_.document.data.adopt_bytes(source.id, source.data);
  if (snapshot.view.transparency_background == transparency_background())
    editor_.session_.view_settings.transparency_background = snapshot.view.transparency_background;
  editor_.session_.saved_view_settings = snapshot.view;
  editor_.session_.path = path;
  const auto file = path.u8string();
  FxBakeStore::instance().set_document_path(editor_.session_.document.id(), std::string(file.begin(), file.end()));
  return success();
}
ActionResult SessionCommands::save(const std::filesystem::path& path, ProjectStorage storage) {
  const auto snapshot = prepare_save();
  const auto result = DocumentCodec::write_atomic(path, snapshot.document, snapshot.view, storage);
  return result.ok ? finish_save(path, snapshot) : result;
}

ActionResult SessionCommands::open(const std::filesystem::path &path, bool as_template) {
  if (editor_.session_.transaction || editor_.session_.text_edit)
    return failure(
        "commit or cancel the active transaction before opening a document");
  Document replacement(false);
  DocumentViewSettings view_settings;
  const auto result = DocumentCodec::read(path, replacement, &view_settings);
  if (!result.ok)
    return result;
  editor_.session_.document = std::move(replacement);
  if (!view_settings.transparency_background)
    view_settings.transparency_background = editor_.session_.default_transparency_background;
  editor_.session_.view_settings = view_settings;
  editor_.session_.saved_view_settings = view_settings;
  editor_.session_.document_open = true;
  ++editor_.session_.document_session_generation;
  editor_.evaluation_.set_canvas_isolation({});
  ++editor_.session_.history_revision;
  editor_.timeline_.keyframe_commit_feedback.reset();
  editor_.timeline_.current_frame = editor_.session_.document.timeline().playback_start;
  editor_.timeline_.playing = false;
  editor_.timeline_.timeline_selection = {};
  editor_.timeline_.motion_path_range.reset();
  editor_.reset_session_artboard();
  editor_.session_.selection = {};
  editor_.session_.pixel_selection = {};
  editor_.session_.selected_effect.reset();
  editor_.session_.selected_audio_fx.clear();
  editor_.session_.selected_point_tag.reset(); editor_.session_.point_tag_editing = false; editor_.session_.selected_constraint_tags.clear();
  editor_.session_.path_components.clear();
  editor_.session_.primary_path_component.reset();
  editor_.tools_.pen_session.reset();
  editor_.tools_.drawing_plane.reset();
  editor_.tools_.pen_active = false;
  editor_.tools_.pencil_stroke.reset();
  editor_.tools_.pencil_active = false;
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  editor_.session_.undo.clear();
  editor_.session_.redo.clear();
  editor_.session_.render_settings_undo.clear(); editor_.session_.render_settings_redo.clear();
  editor_.session_.render_rebase_log.clear(); editor_.session_.render_rebase_base = 0;
  editor_.session_.path = as_template ? std::nullopt : std::optional{path};
  if (!as_template) {
    const auto file = path.u8string();
    FxBakeStore::instance().set_document_path(editor_.session_.document.id(), std::string(file.begin(), file.end()));
  }
  editor_.session_.saved_document = as_template ? Document(false) : editor_.session_.document;
  editor_.evaluation_.evaluator().prune_to(editor_.session_.document);
  editor_.evaluate();
  return success();
}

ActionResult
SessionCommands::close(CloseChoice choice,
                       const std::optional<std::filesystem::path> &save_path) {
  if (choice == CloseChoice::cancel)
    return failure("close cancelled");
  if (choice == CloseChoice::save && dirty()) {
    const auto destination = save_path ? save_path : editor_.session_.path;
    if (!destination)
      return failure("a path is required to save before closing");
    const auto saved = save(*destination);
    if (!saved.ok)
      return saved;
  }
  if (editor_.session_.transaction) {
    const auto cancelled = cancel_transaction();
    if (!cancelled.ok)
      return cancelled;
  }
  editor_.tools_.pencil_stroke.reset();
  editor_.evaluation_.evaluator().invalidate_playback_cache();
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  editor_.session_.document_open = false;
  ++editor_.session_.history_revision;
  editor_.timeline_.keyframe_commit_feedback.reset();
  return success("closed");
}

void EvaluationCommands::inject_evaluation_failure(std::string reason) {
  editor_.evaluation_.evaluator().fail_next(std::move(reason));
  editor_.evaluate();
}

namespace {
// One editor frame, on the evaluation thread: with the document's CMYK conversion (which the UI
// thread has installed) and background cache filling paused.
std::optional<EvaluationWarning> evaluate_editor_frame(RectangleEvaluator& evaluator, const Document& document,
    bool uncached, double frame, const std::optional<Uuid>& artboard) {
  PlaybackForeground foreground;
  const CmykConversionScope cmyk(document);
  evaluator.set_uncached_preview(uncached);
  evaluator.set_stage_inspection(vecto::application::HistogramService::instance().watching());
  return evaluator.evaluate_frame(document, frame, artboard).warning;
}
}  // namespace

const Document& EditorCore::evaluation_source() const noexcept { return effects.effect_preview_document(); }

void EditorCore::evaluate() {
  if (view_scratch_edit_) return;  // a view node's setters run on a scratch copy
  sync_animation_layer_view();
  // Creation and structural commands can replace owners or audio components
  // directly. Panels and menus must never receive a stale audio sub-selection.
  repair_audio_fx_selection();
  if (tools_.effect_compare && !effects.effect_compare_context_valid()) effects.clear_effect_compare_preview();
  (void)masks.update_selection_preview();
  drawing_layers.sync_rig_edits();
  if (timeline_.motion_audition && !motion_audition_context_valid()) { motion.end_motion_audition(); return; }
  const auto& evaluated = evaluation_source();
  const bool uncached = &evaluated != &session_.document;
  const auto current_frame = static_cast<double>(timeline_.current_frame);
  const auto artboard = session_.active_artboard_id;
  // Data Sources (data-sources.md 3.2): the store follows document edits (new, removed and
  // re-optioned sources); each evaluation pins the current tables.
  (void)session_.data_tables.sync(session_.document);
  data_sources.attach_image_decoder();
  session_.data_tables.sync_images(session_.document);
  auto tables = session_.data_tables.snapshot();
  if (evaluation_.asynchronous() && evaluation_.continuous()) {
    // Continuous input never waits. The job evaluates its own copy (copies share intent storage);
    // the UI adopts the published frame on its thread (adopt_published_frame).
    core::interaction_trace("EVALUATE", "mode=post frame=%.2f uncached=%d", current_frame, int(uncached));
    evaluation_.post([document = evaluated, uncached, current_frame, artboard, tables](RectangleEvaluator& evaluator) {
      const double begin = core::interaction_trace_now();
      evaluator.set_data_tables(tables, document);
      auto warning = evaluate_editor_frame(evaluator, document, uncached, current_frame, artboard);
      core::interaction_trace("EVALUATED", "mode=post quality=%d ms=%.1f", int(evaluator.quality()),
          core::interaction_trace_now() - begin);
      return warning;
    });
    return;
  }
  const double trace_begin = core::interaction_trace_now();
  evaluation_.run([&](RectangleEvaluator& evaluator) {
    evaluator.set_data_tables(tables, evaluated);
    auto warning = evaluate_editor_frame(evaluator, evaluated, uncached, current_frame, artboard);
    core::interaction_trace("EVALUATED", "mode=run quality=%d ms=%.1f", int(evaluator.quality()),
        core::interaction_trace_now() - trace_begin);
    return warning;
  });
  core::interaction_trace("EVALUATE", "mode=run frame=%.2f uncached=%d waited_ms=%.1f", current_frame, int(uncached),
      core::interaction_trace_now() - trace_begin);
  node_graphs.refresh_graph_viewport_preview();
}

bool EditorCore::adopt_published_frame() {
  if (!evaluation_.adopt()) return false;
  node_graphs.refresh_graph_viewport_preview();
  return true;
}

void EditorCore::restore(const Snapshot &snapshot, bool selection_only) {
  restore(static_cast<const SnapshotState&>(snapshot), selection_only ? nullptr : &snapshot.document);
}

std::optional<std::vector<Uuid>> EditorCore::history_step_changes(const HistoryEntry& entry, bool undo) const {
  // A step's after document descends from its before document, so its change log names
  // everything between them. That is the whole difference only while the displayed document
  // is still the step's other end: an unrecorded edit since then is not in the step.
  const auto& before = entry.before.document;
  const auto& after = entry.after.document;
  if (!before || !after) return std::nullopt;
  const auto& shown = undo ? *after : *before;
  const auto& document = session_.document;
  if (document.id() != shown.id() || before->id() != after->id() ||
      document.mutation_revision() != shown.mutation_revision() ||
      document.structural_revision() != shown.structural_revision())
    return std::nullopt;
  auto changes = after->changes_since(before->mutation_revision());
  if (!changes || changes->unattributed) return std::nullopt;
  return std::move(changes->nodes);
}

void EditorCore::restore(const SnapshotState &snapshot, const Document* document, const std::vector<Uuid>* changed) {
  const auto shown_revision = session_.document.mutation_revision();
  std::vector<Uuid> invalidated;
  if (document && changed) {
    // A node the step removes leaves no parent in the restored document: its former
    // ancestors there change too.
    invalidated = *changed;
    for (const auto& id : *changed)
      for (auto parent = session_.document.parent_of(id); parent; parent = session_.document.parent_of(*parent))
        invalidated.push_back(*parent);
  }
  if (document) {  // Recent colors never take part in undo/redo (SWATCH-001).
    auto recent = session_.document.id() == document->id() ? session_.document.swatches.swatches().recent : document->swatches.swatches().recent;
    session_.document = *document;
    session_.document.swatches.set_recent_colors(std::move(recent));
    sync_animation_layer_view();
    ++session_.document_restore_generation;
  }
  ++session_.selection_intent_generation;
  session_.selection = snapshot.selection;
  session_.pixel_selection = snapshot.pixel_selection;
  timeline_.timeline_selection = snapshot.timeline_selection;
  session_.selected_effect = snapshot.selected_effect;
  session_.selected_audio_fx = snapshot.selected_audio_fx;
  session_.selected_point_tag = snapshot.selected_point_tag;
  session_.point_tag_editing = snapshot.point_tag_editing;
  session_.selected_constraint_tags = snapshot.selected_constraint_tags;
  tools_.widget_mode = snapshot.widget_mode;
  session_.path_components = snapshot.path_components;
  session_.primary_path_component = snapshot.primary_path_component;
  tools_.pen_session = snapshot.pen_session;
  tools_.pen_active = snapshot.pen_active;
  tools_.pencil_stroke.reset();
  tools_.pencil_active = snapshot.pencil_active;
  repair_session_artboard();
  repair_selection();
  if (!document) {
    if (tools_.effect_compare) { effects.clear_effect_compare_preview(); evaluate(); }
    return;
  }
  timeline_.current_frame = std::clamp(timeline_.current_frame,
                              timeline.active_timeline().playback_start,
                              timeline.active_timeline().playback_end);
  std::erase_if(timeline_.timeline_selection.tracks, [&](const Uuid& id) {
    return !session_.document.find_container_animation_track(id);
  });
  std::erase_if(timeline_.timeline_selection.keys, [&](const TrackKeyRef& ref) {
    const auto* track = session_.document.find_container_animation_track(ref.track);
    return !track || std::ranges::find(track->keys, ref.key,
                                       &AnimationKey::id) == track->keys.end();
  });
  drawing_layers.prune_exposure_selection();
  if (timeline_.timeline_selection.primary_key &&
      std::ranges::find(timeline_.timeline_selection.keys,
                        *timeline_.timeline_selection.primary_key) ==
          timeline_.timeline_selection.keys.end())
    timeline_.timeline_selection.primary_key.reset();
  evaluation_.evaluator().prune_to(session_.document, changed ? &invalidated : nullptr, shown_revision);
  evaluate();
}

void EditorCore::push_history(std::string label, Snapshot before,
                          const std::vector<Uuid>& moved_owners) {
  // A view node's setters run on a scratch copy (edit_view_nodes); the edit records its own step.
  if (view_scratch_edit_) return;
  // A command editing a selected Instance's source leaves it as it was (INSTANCE-002).
  if (view_source_changed(before)) {
    restore(before);
    session_.notice = "The selected Instance follows its master: right-click a field › Localize to change it here, "
                      "or edit the master";
    return;
  }
  append_history(make_history_entry(std::move(label), std::move(before)));
  ++session_.history_revision;
  record_keyframe_insertions(session_.undo.back(), moved_owners);
  if (!session_.redo.empty()) {
    session_.redo.clear();
    evaluation_.evaluator().prune_to(session_.document);
    evaluate(); // Pruning also discards the sampled document used by authored controls.
  }
}

void EditorCore::append_history(HistoryEntry entry) {
  // Bound retained documents. Redo is cleared on every append and undo/redo only
  // move entries between branches, so both stay within the same limit.
  if (session_.undo.size() >= history_limit)
    session_.undo.erase(session_.undo.begin(), session_.undo.end() - static_cast<std::ptrdiff_t>(history_limit - 1));
  session_.undo.push_back(std::move(entry));
}

namespace {
// Sharing equal history documents only saves memory. Unchanged intent keeps its
// revision, so a revision mismatch skips the deep comparison; equal revisions do
// not imply equal intent and still compare deeply.
bool same_history_document(const Document& left, const Document& right) {
  return left.mutation_revision() == right.mutation_revision() && left == right;
}
} // namespace

HistoryEntry EditorCore::make_history_entry(std::string label, Snapshot before) {
  auto before_document = retained_history_document(before.document);
  if (!before_document) before_document = std::make_shared<Document>(std::move(before.document));
  auto after_document = same_history_document(*before_document, session_.document)
      ? before_document : retained_history_document(session_.document);
  if (!after_document) after_document = std::make_shared<Document>(session_.document);
  const auto epoch = render_rebase_epoch();
  return {std::move(label),
      {std::move(static_cast<SnapshotState&>(before)), std::move(before_document), epoch},
      {snapshot_state(), std::move(after_document), epoch}};
}

#include "keyframe_commit_feedback.inc"

void EditorCore::push_selection_history(Snapshot before) {
  if (session_.transaction || session_.text_edit || before.selection == session_.selection) return;
  append_history({"Select Objects", {std::move(static_cast<SnapshotState&>(before)), {}},
      {snapshot_state(), {}}, {}, {}, true});
  session_.redo.clear();
  ++session_.history_revision;
}

Snapshot EditorCore::snapshot(bool selection_only) const {
  return {snapshot_state(), selection_only ? Document(false) : session_.document};
}

SnapshotState EditorCore::snapshot_state() const {
  return {session_.selection,
          session_.selected_effect,
          session_.path_components,
          session_.primary_path_component,
          tools_.pen_session,
          tools_.pen_active,
          tools_.pencil_active,
          timeline_.timeline_selection,
          session_.selected_point_tag,
          session_.point_tag_editing,
          tools_.widget_mode, session_.pixel_selection, session_.selected_constraint_tags, session_.selected_audio_fx};
}

std::shared_ptr<const Document> EditorCore::retained_history_document(const Document& document) const {
  // Bound comparison work independently of the length of the undo history.
  std::size_t inspected{};
  for (auto it = session_.undo.rbegin(); it != session_.undo.rend() && inspected++ < 8; ++it) {
    for (const auto* candidate : {&it->after, &it->before})
      if (candidate->document && candidate->render_epoch == render_rebase_epoch() &&
          same_history_document(*candidate->document, document)) return candidate->document;
  }
  return {};
}

ActionResult EditorCore::structural_action(std::string label,
                                       const std::function<bool()> &mutation) {
  if (!session_.document_open)
    return failure("cannot edit a closed document");
  if (session_.transaction)
    return failure("cannot edit structure while a transaction is active");
  const auto before = snapshot();
  if (!mutation())
    return failure("operation made no change");
  if (!session_.document.fx_branch_sources().empty() && !session_.document.finite()) {
    restore(before);
    return failure("This change would create a cyclic dependency between FX branches. Nothing was changed.");
  }
  repair_session_artboard();
  repair_selection();
  evaluate();
  push_history(std::move(label), before);
  return success();
}

void EditorCore::reset_session_artboard() {
  session_.active_artboard_index_hint = 0;
  session_.active_artboard_id = session_.document.artboards().front().id;
}

void EditorCore::repair_session_artboard() {
  const auto found = std::ranges::find(
      session_.document.artboards(), session_.active_artboard_id, &ArtboardIntent::id);
  if (found != session_.document.artboards().end()) {
    session_.active_artboard_index_hint =
        static_cast<std::size_t>(found - session_.document.artboards().begin());
    return;
  }
  session_.active_artboard_index_hint =
      std::min(session_.active_artboard_index_hint, session_.document.artboards().size() - 1);
  session_.active_artboard_id = session_.document.artboards()[session_.active_artboard_index_hint].id;
}

void EditorCore::repair_audio_fx_selection() {
  if (session_.selected_effect || session_.selected_point_tag || !session_.selected_constraint_tags.empty()) {
    session_.selected_audio_fx.clear();
    return;
  }
  std::vector<AudioFxSelection> audio_selection;
  for (auto ref : session_.selected_audio_fx) {
    if (!contains(session_.selection.ordered, ref.owner)) continue;
    if (!audio_fx_tag(session_.document, ref)) {
      // A deleted effect falls back to its surviving chain; a deleted chain
      // falls back to the already-selected clip. Never retain a dead effect ID.
      ref.effect = {};
      if (!audio_fx_tag(session_.document, ref)) continue;
    }
    if (std::ranges::find(audio_selection, ref) == audio_selection.end()) audio_selection.push_back(ref);
  }
  session_.selected_audio_fx = std::move(audio_selection);
}

void EditorCore::repair_selection() {
  repair_audio_fx_selection();
  std::erase_if(session_.selection.ordered,
                [&](const auto &id) { return !session_.document.contains_node(id); });
  if (session_.selection.primary &&
      !contains(session_.selection.ordered, *session_.selection.primary)) {
    session_.selection.primary = session_.selection.ordered.empty()
                             ? std::nullopt
                             : std::optional<Uuid>{session_.selection.ordered.back()};
  }
  if (session_.selection.range_anchor &&
      !session_.document.contains_node(*session_.selection.range_anchor)) {
    session_.selection.range_anchor = session_.selection.primary;
  }
  if (session_.selected_effect) {
    const auto *owner_effects =
        session_.document.effects.effect_entries(session_.selected_effect->definition, session_.selected_effect->effect);
    if (!owner_effects || std::ranges::find(*owner_effects, session_.selected_effect->effect,
                                      &EffectEntry::id) == owner_effects->end())
      session_.selected_effect.reset();
  }
  if (!point_tags.active_point_selection_tag()) session_.point_tag_editing = false;
  const auto component_exists = [&](const PathComponentRef &component) {
    if (!session_.selection.primary || component.owner != *session_.selection.primary)
      return false;
    // Points of a Path, or of a 3D Spline's curve.
    const auto *path = find_curve(session_.document, component.owner);
    if (!path)
      return false;
    const auto contour = std::ranges::find(path->contours, component.contour,
                                           &PathContourIntent::id);
    if (contour == path->contours.end())
      return false;
    const auto anchor = std::ranges::find(contour->anchors, component.anchor,
                                          &PathAnchorIntent::id);
    if (anchor == contour->anchors.end())
      return false;
    // A 3D Spline handle may leave the plane without any X or Y extent.
    const auto *spline = session_.document.splines_3d.find(component.owner);
    const auto depth = spline ? spline_3d_depth(*spline, anchor->id) : Spline3DAnchorDepth{};
    if (component.component == PathComponent::incoming_handle)
      return anchor->incoming.has_value() || depth.incoming != 0.0;
    if (component.component == PathComponent::outgoing_handle)
      return anchor->outgoing.has_value() || depth.outgoing != 0.0;
    return true;
  };
  std::erase_if(session_.path_components,
                [&](const auto &value) { return !component_exists(value); });
  if (session_.primary_path_component && !component_exists(*session_.primary_path_component))
    session_.primary_path_component.reset();
  if (session_.primary_path_component &&
      std::ranges::find(session_.path_components, *session_.primary_path_component) ==
          session_.path_components.end())
    session_.path_components.push_back(*session_.primary_path_component);
  if (tools_.pen_session) {
    const auto *path = find_curve(session_.document, tools_.pen_session->owner);
    const auto contour =
        path ? std::ranges::find(path->contours, tools_.pen_session->contour,
                                 &PathContourIntent::id)
             : std::vector<PathContourIntent>::const_iterator{};
    const bool valid =
        path && contour != path->contours.end() && !contour->closed &&
        !contour->anchors.empty() &&
        std::ranges::find(contour->anchors, tools_.pen_session->endpoint,
                          &PathAnchorIntent::id) != contour->anchors.end();
    if (!valid)
      tools_.pen_session.reset();
  }
}
} // namespace vecto::core
