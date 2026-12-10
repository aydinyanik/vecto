void VectoWindow::navigate_history(bool redo, QWidget* focus) {
  if (ime_composing_ || (editor_.session.text_edit() &&
      !editor_.session.text_edit()->composition.empty())) return;
  if (!focus) focus = QApplication::focusWidget();
  if (local_text_history(focus, redo)) return;
  if (color_mixer_ && color_mixer_->claims_history(redo)) return;
  if (auto* spin = history_spin_box(focus)) spin->interpretText();
  if (editor_.session.text_edit()) {
    const auto finished = canvas_->finish_text_edit_for_external_action();
    if (!finished.ok) { show_warning(QString::fromStdString(finished.message)); return; }
  }
  if (editor_.session.transaction_active()) {
    const auto finished = editor_.session.commit_transaction();
    if (!finished.ok) { show_warning(QString::fromStdString(finished.message)); return; }
  }
  const auto result = redo ? editor_.session.redo() : editor_.session.undo();
  if (!result.ok) { show_warning(QString::fromStdString(result.message)); return; }
  canvas_->submit_scene();
  sync_panels();
}
