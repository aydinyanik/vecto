#include "vecto/core/editor_core.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include <utility>
#include <algorithm>
#include <unordered_map>

namespace vecto::core {
ActionResult ArtboardCommands::apply_render_settings(const ArtboardIntent& draft) {
  return apply_render_settings(std::vector<ArtboardIntent>{draft});
}
ActionResult ArtboardCommands::apply_render_settings(const std::vector<ArtboardIntent>& drafts) {
  return replace_render_settings(drafts, true);
}
ActionResult ArtboardCommands::set_overwrite_sequences_without_asking(bool value) {
  if (!editor_.session_.document_open) return {false, "Open a document first"};
  if (editor_.session_.document.overwrite_sequences_without_asking() == value) return {true, {}};
  return editor_.structural_action(value ? "Overwrite Sequences Without Asking" : "Ask Before Overwriting Sequences",
      [&] { return editor_.session_.document.set_overwrite_sequences_without_asking(value); });
}
ActionResult ArtboardCommands::replace_render_settings(const std::vector<ArtboardIntent>& drafts, bool record) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit || editor_.tools_.pencil_stroke)
    return {false, "Finish or cancel the active edit before changing render settings"};
  RenderSettingsEdit edit;
  auto next = editor_.session_.document;
  for (const auto& draft : drafts) {
    const auto* board = next.find_artboard(draft.id);
    if (!board || !valid_render_settings(draft)) return {false, "Invalid render settings"};
    if (artboard_render_values(*board) == artboard_render_values(draft) &&
        board->render_settings == draft.render_settings &&
        board->batch_selected == draft.batch_selected) continue;
    edit.before.push_back(*board);
    if (!next.apply_render_settings(draft)) return {false, "Render settings could not be applied"};
    edit.after.push_back(*next.find_artboard(draft.id));
  }
  if (edit.before.empty()) return {true, "Render settings unchanged"};
  if (!next.finite()) return {false, "Render settings could not be applied"};
  const bool visual = next.mutation_revision() != editor_.session_.document.mutation_revision();
  editor_.session_.document = std::move(next);
  // Main history stores whole documents. Log this window's changed settings so
  // a later artwork Undo/Redo replays them instead of restoring stale values.
  // Do this once per completed gesture, never for each scrub/picker preview.
  editor_.log_render_rebase(edit);
  if (visual) editor_.evaluate();
  if (record) {
    if (editor_.session_.render_settings_undo.size() == editor_.history_limit) editor_.session_.render_settings_undo.erase(editor_.session_.render_settings_undo.begin());
    editor_.session_.render_settings_undo.push_back(std::move(edit));
    editor_.session_.render_settings_redo.clear();
  }
  return {true, "Render settings applied"};
}
void EditorCore::log_render_rebase(const RenderSettingsEdit& edit) {
  // Drop edits that every history snapshot already includes.
  auto oldest = render_rebase_epoch();
  for (const auto* history : {&session_.undo, &session_.redo}) for (const auto& entry : *history)
    for (const auto* snapshot : {&entry.before, &entry.after})
      if (snapshot->document) oldest = std::min(oldest, snapshot->render_epoch);
  session_.render_rebase_log.erase(session_.render_rebase_log.begin(),
      session_.render_rebase_log.begin() + static_cast<std::ptrdiff_t>(oldest - session_.render_rebase_base));
  session_.render_rebase_base = oldest;
  session_.render_rebase_log.push_back(edit);
  if (session_.render_rebase_log.size() < history_limit) return;

  // An old artwork snapshot can pin every settings edit (including local Undo/
  // Redo). Periodically checkpoint the bounded history, copying shared documents
  // once, rather than retaining an unbounded replay log or copying on every edit.
  const auto epoch = render_rebase_epoch();
  std::unordered_map<const Document*, std::shared_ptr<const Document>> rebased;
  for (auto* history : {&session_.undo, &session_.redo}) for (auto& entry : *history)
    for (auto* snapshot : {&entry.before, &entry.after}) {
      if (!snapshot->document || snapshot->render_epoch == epoch) continue;
      auto [found, inserted] = rebased.try_emplace(snapshot->document.get());
      if (inserted) {
        std::optional<Document> storage;
        (void)rebased_history_document(*snapshot, storage);
        found->second = storage ? std::make_shared<Document>(std::move(*storage)) : snapshot->document;
      }
      snapshot->document = found->second;
      snapshot->render_epoch = epoch;
    }
  session_.render_rebase_log.clear();
  session_.render_rebase_base = epoch;
}
const Document* EditorCore::rebased_history_document(const HistorySnapshot& snapshot,
                                                 std::optional<Document>& storage) const {
  if (!snapshot.document) return nullptr;
  const auto epoch = std::max(snapshot.render_epoch, session_.render_rebase_base);
  if (epoch >= render_rebase_epoch()) return snapshot.document.get();
  storage.emplace(*snapshot.document);
  for (auto index = static_cast<std::size_t>(epoch - session_.render_rebase_base); index < session_.render_rebase_log.size(); ++index) {
    const auto& edit = session_.render_rebase_log[index];
    for (std::size_t i = 0; i < edit.before.size(); ++i) storage->rebase_render_settings(edit.before[i], edit.after[i]);
  }
  return &*storage;
}
ActionResult ArtboardCommands::undo_render_settings() { return navigate_render_settings_history(false); }
ActionResult ArtboardCommands::redo_render_settings() { return navigate_render_settings_history(true); }
ActionResult ArtboardCommands::navigate_render_settings_history(bool redo) {
  auto& source = redo ? editor_.session_.render_settings_redo : editor_.session_.render_settings_undo;
  auto& destination = redo ? editor_.session_.render_settings_undo : editor_.session_.render_settings_redo;
  if (source.empty()) return {false, redo ? "No render settings to redo" : "No render settings to undo"};
  const auto& edit = source.back();
  const auto& from = redo ? edit.before : edit.after;
  const auto& to = redo ? edit.after : edit.before;
  std::vector<ArtboardIntent> drafts;
  for (std::size_t i = 0; i < from.size(); ++i) {
    const auto* board = editor_.session_.document.find_artboard(to[i].id);
    if (!board) return {false, "The render settings artboard is unavailable"};
    drafts.push_back(*board);
    patch_render_settings(drafts.back(), from[i], to[i]);
  }
  const auto result = replace_render_settings(drafts, false);
  if (!result.ok) return result;
  destination.push_back(std::move(source.back())); source.pop_back();
  return {true, redo ? "Render settings redone" : "Render settings undone"};
}
ActionResult ArtboardCommands::apply_artboard_settings(const ArtboardIntent& draft, ResizeAnchor anchor,
                                                      bool resize_artwork) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit || editor_.tools_.pencil_stroke)
    return {false, "Finish or cancel the active edit before changing artboard settings"};
  const auto* board = editor_.session_.document.find_artboard(draft.id);
  if (!board || !valid_artboard_settings(draft.settings, draft.width, draft.height))
    return {false, "Invalid artboard settings: check dimensions, resolution and margins"};
  if (board->width == draft.width && board->height == draft.height &&
      board->settings == draft.settings && board->background == draft.background &&
      board->transparent_background == draft.transparent_background) return {true, "Artboard settings unchanged"};
  auto next = editor_.session_.document;
  if (!next.apply_artboard_settings(draft, anchor, resize_artwork) || !next.finite())
    return {false, "Artboard settings could not be applied; check locked artwork"};
  auto before = editor_.snapshot();
  const bool visual = next.mutation_revision() != editor_.session_.document.mutation_revision();
  editor_.session_.document = std::move(next);
  if (visual) editor_.evaluate();
  editor_.append_history(editor_.make_history_entry("Artboard Settings", std::move(before)));
  if (!visual) editor_.session_.undo.back().page_settings_artboard = draft.id;
  ++editor_.session_.history_revision; editor_.session_.redo.clear();
  return {true, "Artboard settings applied"};
}
ActionResult ArtboardCommands::apply_output_preset(const Uuid& id, RasterExportPreset preset) {
  return apply_output_presets({id},preset);
}
ActionResult ArtboardCommands::apply_output_presets(const std::vector<Uuid>& ids, RasterExportPreset preset) {
  if (!editor_.session_.document_open) return {false, "Open a document before applying render settings"};
  if (editor_.session_.transaction || editor_.session_.text_edit || editor_.tools_.pencil_stroke)
    return {false, "Finish or cancel the active edit before applying render settings"};
  preset = canonical_output_preset(preset);
  if (!valid_output_preset(preset)) return {false, "Invalid render settings"};
  if(ids.empty()) return {false,"Choose artboards before applying render settings"};
  std::vector<Uuid> targets;
  for(const auto& id:ids) {
    const auto* board=editor_.session_.document.find_artboard(id);
    if(!board) return {false,"A target artboard no longer exists"};
    if(board->output_preset!=preset && std::ranges::find(targets,id)==targets.end()) targets.push_back(id);
  }
  if(targets.empty()) return {true,"Render settings unchanged"};
  auto before = editor_.snapshot();
  for(const auto& id:targets) (void)editor_.session_.document.set_output_preset(id,preset);
  // Nonvisual metadata. Do not evaluate, prune, retime or enter Auto Key.
  // Clearing a redo branch here needs no prune: no evaluated resource was added.
  auto entry = editor_.make_history_entry("Apply Render Settings", std::move(before));
  entry.output_artboards = std::move(targets);
  editor_.append_history(std::move(entry));
  ++editor_.session_.history_revision;
  editor_.session_.redo.clear();
  return {true, "Render settings applied"};
}

ActionResult ArtboardCommands::set_render_range_to_preview() {
  const auto& session = editor_.session_;
  const auto* board = session.document.find_artboard(session.active_artboard_id);
  if (!board) return {false, "No active artboard"};
  const auto& scene = board->timeline;
  auto start = scene.playback_start;
  auto end = scene.playback_end;
  const auto& preview = editor_.timeline_;
  if (preview.preview_artboard == board->id && preview.preview_range) {
    start = std::clamp(preview.preview_range->playback_start, scene.playback_start, scene.playback_end);
    end = std::clamp(preview.preview_range->playback_end, scene.playback_start, scene.playback_end);
  }
  auto edited = *board;
  auto* setting = active_render_setting(edited);
  if (!setting) return {false, "No active render setting"};
  setting->request.frames = RenderFrameMode::custom;
  setting->request.start = start;
  setting->request.end = end;
  setting->request.step = 1;
  // The artboard Start/End is the active setting's Timeline Range; it takes the same frames.
  edited.timeline.playback_start = start;
  edited.timeline.playback_end = end;
  return apply_render_settings(edited);
}

std::size_t ArtboardCommands::render_settings_undo_size() const noexcept { return editor_.session_.render_settings_undo.size(); }

std::size_t ArtboardCommands::render_settings_redo_size() const noexcept { return editor_.session_.render_settings_redo.size(); }

} // namespace vecto::core
