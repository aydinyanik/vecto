void OutputPanel::apply_settings() {
  auto& s=*state_; if(s.busy || !s.dirty()) { summarize(); return; }
  if(s.target!=s.editor.session.active_artboard_id() || s.session!=s.editor.session.document_session_generation()) {
    summarize(); return;
  }
  const auto* board=s.editor.session.document().find_artboard(s.target);
  const auto* entry=board?core::find_render_setting(*board,s.setting):nullptr;
  if(!entry || core::render_setting_values(*board,*entry)!=s.values_baseline || entry->request!=s.request_baseline) {
    summarize(); return;
  }
  auto configured=*board;
  auto selected=std::ranges::find(configured.render_settings,s.setting,&core::RenderSetting::id);
  if(selected->inactive) selected->inactive=s.render_values(); else core::set_artboard_render_values(configured,s.render_values());
  selected->request=s.request;
  const auto result=s.editor.artboards.apply_render_settings(configured);
  s.status->setText(QString::fromStdString(result.message));
  if(result.ok) {
    // Retain the focused text buffer and its typing history on automatic commits.
    s.values_baseline=s.render_values(); s.request_baseline=s.request; s.committed=s.draft;
    if(s.changed) s.changed();
  }
  summarize();
}
void OutputPanel::navigate_settings_history(bool redo,QWidget* focus) {
  auto& s=*state_; if(s.busy) return;
  if(!focus) focus=QApplication::focusWidget();
  if(local_text_history(focus,redo)) { apply_settings(); return; }
  detail::finish_field_menu_edit(detail::field_menu_editor(focus));
  s.background_color->cancelEditing();
  apply_settings();
  const auto result=redo?s.editor.artboards.redo_render_settings():s.editor.artboards.undo_render_settings();
  s.status->setText(QString::fromStdString(result.message));
  if(result.ok) {
    if(const auto* board=s.editor.session.document().find_artboard(s.target)) load_render_setting(*board,s.setting);
    if(s.changed) s.changed();
  }
  summarize();
}
