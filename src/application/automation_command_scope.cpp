#include "automation_command_scope.hpp"
#include "vecto/core/editor_core.hpp"
#include <algorithm>
#include <span>

namespace vecto::core {
namespace {
// The parts of the selection state automation commands borrow as their context.
void apply_selection(DocumentSession& session, const SnapshotState& state) {
  session.selection = state.selection;
  session.selected_effect = state.selected_effect;
  session.path_components = state.path_components;
  session.primary_path_component = state.primary_path_component;
  session.selected_point_tag = state.selected_point_tag;
  session.point_tag_editing = state.point_tag_editing;
  session.selected_constraint_tags = state.selected_constraint_tags;
  session.selected_audio_fx = state.selected_audio_fx;
}
void patch_selection(SnapshotState& target, const SnapshotState& state) {
  target.selection = state.selection;
  target.selected_effect = state.selected_effect;
  target.path_components = state.path_components;
  target.primary_path_component = state.primary_path_component;
  target.selected_point_tag = state.selected_point_tag;
  target.point_tag_editing = state.point_tag_editing;
  target.selected_constraint_tags = state.selected_constraint_tags;
  target.selected_audio_fx = state.selected_audio_fx;
}
// The steps recorded since the scope began: the entries after the saved stack's last one (found by its snapshots, since
// the history cap drops entries at the front). Counting revisions would overcount commands that fold a recorded step
// into a later one (Draw Bone pops its creation step into the drawing's). The saved entry can only stay at its index or
// move toward the front, and selection-only entries (no documents) must also match by selection, so a "Select Objects"
// the command records is never mistaken for the caller's last step.
std::size_t recorded_steps(const std::vector<HistoryEntry>& now, const std::vector<HistoryEntry>& saved,
                           std::uint64_t revisions) {
  if (saved.empty()) return now.size();
  const auto& last = saved.back();
  for (std::size_t i = std::min(now.size(), saved.size()); i-- > 0;)
    if (now[i].label == last.label && now[i].selection_only == last.selection_only &&
        now[i].before.document == last.before.document && now[i].after.document == last.after.document &&
        (!last.selection_only ||
         (now[i].before.selection == last.before.selection && now[i].after.selection == last.after.selection)))
      return now.size() - 1 - i;
  return static_cast<std::size_t>(std::min<std::uint64_t>(now.size(), revisions));
}
}  // namespace

AutomationCommandScope::AutomationCommandScope(EditorCore& editor)
    : editor_(editor), caller_(editor.snapshot_state()), undo_(editor.session_.undo), redo_(editor.session_.redo),
      history_(editor.session_.history_revision), selection_generation_(editor.session_.selection_intent_generation) {}

void AutomationCommandScope::context(const std::vector<Uuid>& objects, const std::vector<Uuid>& tags) {
  auto& session = editor_.session_;
  session.selection = {};
  session.selection.ordered = objects;
  if (!objects.empty()) session.selection.primary = session.selection.range_anchor = objects.front();
  session.selected_effect.reset();
  session.path_components.clear();
  session.primary_path_component.reset();
  session.selected_point_tag.reset();
  session.point_tag_editing = false;
  session.selected_constraint_tags = tags;
  session.selected_audio_fx.clear();
}

void AutomationCommandScope::audio_context(const std::vector<Uuid>& clips, const std::vector<AudioFxSelection>& rows) {
  context(clips);
  editor_.session_.selected_audio_fx = rows;
}

void AutomationCommandScope::curve_context(const Uuid& curve, const std::optional<PointSelectionTagRef>& tag,
                                           const std::vector<PathComponentRef>& anchors) {
  context({curve});
  editor_.session_.selected_point_tag = tag;
  editor_.session_.path_components = anchors;
}

AutomationCommandScope::Outcome AutomationCommandScope::finish(bool ok, const std::string& label, bool keep_selection) {
  auto& session = editor_.session_;
  const auto steps = recorded_steps(session.undo, undo_, session.history_revision - history_);
  Outcome outcome;
  if (!ok) {
    if (steps > 0 && session.undo.size() >= steps) {
      // Back to the document before the first recorded step, with the history as it was.
      const auto& first = session.undo[session.undo.size() - steps].before;
      const auto restore_generation = session.document_restore_generation;
      editor_.restore(caller_, first.document.get());
      session.document_restore_generation = restore_generation;
      session.undo = std::move(undo_);
      session.redo = std::move(redo_);
      session.history_revision = history_;
    }
    apply_selection(session, caller_);
    session.selection_intent_generation = selection_generation_;
    return outcome;
  }
  if (!keep_selection) apply_selection(session, caller_);
  if (steps == 0 || session.undo.size() < steps) {
    if (session.selection_intent_generation != selection_generation_) ++session.selection_intent_generation;
    return outcome;
  }
  const auto first = session.undo.size() - steps;
  auto& entry = session.undo[first];
  if (steps > 1) {
    // Selection-only entries (a command's own selection) carry no document: the merged step takes the documents of
    // the first and last entries that have one.
    const auto merged = std::span(session.undo).subspan(first);
    const auto first_document = std::ranges::find_if(merged, [](const HistoryEntry& e) { return !e.selection_only; });
    if (entry.selection_only && first_document != merged.end()) {
      entry.before.document = first_document->before.document;
      entry.before.render_epoch = first_document->before.render_epoch;
      entry.selection_only = false;
    }
    std::shared_ptr<const Document> last_document;
    std::uint64_t last_epoch{};
    for (const auto& e : merged)
      if (!e.selection_only) { last_document = e.after.document; last_epoch = e.after.render_epoch; }
    entry.after = session.undo.back().after;
    if (session.undo.back().selection_only && last_document) {
      entry.after.document = last_document;
      entry.after.render_epoch = last_epoch;
    }
    session.undo.erase(session.undo.begin() + static_cast<std::ptrdiff_t>(first) + 1, session.undo.end());
  }
  if (!label.empty()) entry.label = label;
  patch_selection(entry.before, caller_);
  if (!keep_selection) patch_selection(entry.after, caller_);
  outcome.recorded = true;
  outcome.label = entry.label;
  return outcome;
}
}  // namespace vecto::core
