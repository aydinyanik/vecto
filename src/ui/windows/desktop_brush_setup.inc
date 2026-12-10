    brush_panel_ = new BrushPanel(editor_,{
        .targets=[this] {
          std::vector<vecto::core::AppearanceEntrySelection> selected;
          if(attributes_panel_->appearance_attributes() && attributes_panel_->appearance_attributes()->isVisible())
            for(const auto& entry:attributes_panel_->appearance_attributes()->brushSelections())
              if(selected_brush_entry(editor_.session.document(),entry)) selected.push_back(entry);
          return selected;
        },
        .preview=[this] {canvas_->submit_scene();},
        .changed=[this] {canvas_->submit_scene();sync_panels();},
        .failed=[this](QString error) {show_status(std::move(error));},
        .smoothing=[this] {return canvas_->pencil_smoothness()/100.0;},
        .set_smoothing=[this](double value) {
          canvas_->set_pencil_smoothness(value*100.0);
          if (pencil_context_->smoothness()) {
            const QSignalBlocker blocker(pencil_context_->smoothness());
            pencil_context_->smoothness()->setValue(canvas_->pencil_smoothness());
          }
        },
        .shelf_changed=[this] {if(brush_shelf_)brush_shelf_->refresh();},
        .brush_selected=[this](std::optional<vecto::core::Uuid> id) {if(brush_shelf_)brush_shelf_->recordBrushUse(id);}
    },workspace_docks_->panelDock(QStringLiteral("brushes")));
