#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::core {

TransparencyBackground SessionCommands::transparency_background() const noexcept {
  return editor_.session_.view_settings.transparency_background.value_or(
      editor_.session_.default_transparency_background);
}

void SessionCommands::set_default_transparency_background(TransparencyBackground value) noexcept {
  if (transparency_background_name(value).empty()) return;
  editor_.session_.default_transparency_background = value;
  if (!editor_.session_.view_settings.transparency_background) {
    editor_.session_.view_settings.transparency_background = value;
    editor_.session_.saved_view_settings.transparency_background = value;
  }
}

const ObjectManagerViewSettings& SessionCommands::object_manager_view_settings() const noexcept {
  return editor_.session_.view_settings.object_manager;
}

void SessionCommands::set_object_manager_row_collapsed(std::string key, bool collapsed) {
  if (!editor_.session_.document_open || key.empty()) return;
  auto& rows = editor_.session_.view_settings.object_manager.collapsed_rows;
  if (collapsed) rows.insert(std::move(key));
  else rows.erase(key);
}

void SessionCommands::set_object_manager_collapsed_tags(std::set<std::string> keys) {
  if (editor_.session_.document_open)
    editor_.session_.view_settings.object_manager.collapsed_tags = std::move(keys);
}

const std::optional<MaterialPreviewViewSettings>& SessionCommands::material_preview_view_settings() const noexcept {
  return editor_.session_.view_settings.material_preview;
}

void SessionCommands::set_material_preview_view_settings(MaterialPreviewViewSettings settings) {
  if (editor_.session_.document_open) editor_.session_.view_settings.material_preview = std::move(settings);
}

ActionResult SessionCommands::set_transparency_background(TransparencyBackground value) {
  if (!editor_.session_.document_open) return {false, "no document is open"};
  if (transparency_background_name(value).empty()) return {false, "invalid transparency background"};
  if (value != transparency_background()) editor_.session_.view_settings.transparency_background = value;
  editor_.session_.default_transparency_background = value;
  return {true, {}};
}

ActionResult SessionCommands::new_document() {
  if (editor_.session_.transaction || editor_.session_.text_edit)
    return {false, "cannot create a document while an edit transaction is active"};
  editor_.session_.document = Document::make_new();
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
  editor_.session_.selected_graph_nodes.reset();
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
  editor_.session_.path.reset();
  editor_.session_.saved_document = editor_.session_.document;
  editor_.session_.view_settings = {editor_.session_.default_transparency_background};
  editor_.session_.saved_view_settings = editor_.session_.view_settings;
  editor_.evaluation_.evaluator().prune_to(editor_.session_.document);
  editor_.evaluate();
  return {true, {}};
}

}  // namespace vecto::core
