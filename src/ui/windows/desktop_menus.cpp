#include "desktop_window.hpp"

namespace vecto_desktop {

void VectoWindow::paste_clipboard() {
  if (typing_context() || ime_composing_) return;
  // Copied pixels paste as a new Paint Layer above the selection.
  if (clipboard_holds_pixels()) {
    canvas_->paste_copied_pixels();
    sync_panels();
    return;
  }
  const auto ids = copied_object_ids();
  if (ids.empty() && canvas_->paste_image_from_clipboard && clipboard_has_image()) {
    canvas_->paste_image_from_clipboard();
    return;
  }
  const auto result = paste_copied_objects(editor_);
  if (!result.ok) show_warning(QString::fromStdString(result.message));
  else { canvas_->submit_scene(); sync_panels(); }
}

void VectoWindow::delete_selected_objects() {
  if (object_manager_->tree()->deleteFocusedTag()) return;
  const auto finished = canvas_->finish_text_edit_for_external_action();
  if (!finished.ok) {
    show_status(QString::fromStdString(finished.message));
    return;
  }
  const auto result = editor_.point_tags.active_point_selection_tag()
      ? editor_.point_tags.delete_point_selection_tag() : editor_.hierarchy.delete_selection();
  if (!result.ok) show_warning(QString::fromStdString(result.message));
  else { canvas_->submit_scene(); sync_panels(); }
}

}  // namespace vecto_desktop
