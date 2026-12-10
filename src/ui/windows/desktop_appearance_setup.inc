    appearance_settings_popover_ = new AppearanceSettingsPopover(editor_,
        [this] { canvas_->submit_scene(); sync_panels(); },
        [this] { canvas_->update_overlays(nullptr,false); canvas_->submit_scene(); },
        [this](QString error) { show_warning(error); },
        [this](const vecto::core::AppearanceEntrySelection& selection, int spacing) {
          canvas_->begin_gradient_sampling(selection, spacing);
        },
        this, [this](QPoint global) {
          return canvas_->object_reference_at_global(global);
        }, progress);
    const auto inspect_appearance = [this](vecto::core::Uuid style) {
      const auto* tag = editor_.session.document().appearance.find_style_tag(style);
      if (!tag) return;
      if (const auto owner = object_manager_->tree()->rowIndex(QString::fromStdString(tag->owner.text())); owner.isValid())
        object_manager_->tree()->focusStyle(owner, style);
      canvas_->update_overlays();
      sync_panels();
      if (!editor_.session.selected_effect()) attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->appearance_attributes());
      workspace_docks_->activatePanel(QStringLiteral("attributes"));
    };
    attributes_panel_->appearance_attributes()->set_inspect_requested(inspect_appearance);
    appearance_settings_popover_->set_inspect_requested(inspect_appearance);
    const auto select_appearance_entry = [this](
        std::optional<vecto::core::AppearanceEntrySelection> selection) {
      if (!canvas_->set_appearance_tool_selection(std::move(selection))) return;
      canvas_->update_overlays();
      canvas_->submit_scene();
      // Keep the live appearance rows intact during click/drag selection.
      gradient_context_->refresh();
      if (canvas_->gradient_tool_active()) apply_layout();
    };
    attributes_panel_->appearance_attributes()->set_entry_selection_changed(select_appearance_entry);
    appearance_settings_popover_->set_entry_selection_changed(select_appearance_entry);
    if (progress) progress(QStringLiteral("Arranging inspector tabs..."));
    attributes_panel_->finish_tabs();
