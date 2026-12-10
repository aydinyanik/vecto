    object_manager_->tree()->installEventFilter(this);
    object_manager_->tree()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(object_manager_->tree(), &QAbstractItemView::clicked, this, [this](const QModelIndex& index) {
      // Commands below can sync the rows; the persistent index follows them.
      const QPersistentModelIndex item = index;
      object_manager_->tree()->focusTagForRow(item);
      const auto row_kind = item.data(Qt::UserRole + 1).toString();
      if (object_manager_->tree()->activateAudioFx(item)) return;
      if (row_kind == QStringLiteral("selection-set-output") || row_kind == QStringLiteral("member-selection-set")) {
        const vecto::core::Uuid owner{item.data(Qt::UserRole + 2).toString().toStdString()};
        const auto result = editor_.session.set_selection(owner);
        if (!result.ok) show_warning(QString::fromStdString(result.message));
        else {
          sync_panels();
          // The press highlighted this row; reapply the owner selection even when it was already selected.
          object_manager_->tree()->syncRows(false, true);
          if (row_kind == QStringLiteral("selection-set-output")) attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->generate_output_attributes());
        }
        return;
      }
      if(row_kind==QStringLiteral("attachment-tag")) {
        const vecto::core::Uuid owner{item.data(Qt::UserRole+2).toString().toStdString()};
        (void)editor_.session.set_selection({owner},owner);sync_panels();object_manager_->tree()->syncRows(false,true);attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->physics_attributes_scroll());return;
      }
      if (row_kind == QStringLiteral("point-selection-tag")) {
        const auto result = editor_.point_tags.select_point_selection_tag(vecto::core::PointSelectionTagRef{
            vecto::core::Uuid{item.data(Qt::UserRole + 2).toString().toStdString()},
            vecto::core::Uuid{item.data(Qt::UserRole).toString().toStdString()}});
        if (!result.ok) show_warning(QString::fromStdString(result.message));
        else { canvas_->submit_scene(); sync_panels(); }
        return;
      }
      (void)editor_.point_tags.select_point_selection_tag(std::nullopt);
      if (row_kind == QStringLiteral("appearance-add-effect")) {
        show_manager_effect_menu(item);
        return;
      }
      if (row_kind == QStringLiteral("repeat-add-step")) {
        // Append an empty Step as the Repeat's last child; its order sets the iterations it runs.
        const vecto::core::Uuid repeat{item.data(Qt::UserRole + 2).toString().toStdString()};
        auto result = editor_.session.set_selection(repeat);
        if (result.ok) result = editor_.creation.create_generate(vecto::core::GenerateModifierKind::repeat_step, vecto::core::CreationMode::child);
        if (!result.ok) show_warning(QString::fromStdString(result.message));
        else { canvas_->submit_scene(); sync_panels(); }
        return;
      }
      if (row_kind == QStringLiteral("fx-add-step")) {
        // Append an empty Step as the FX Group's last child; its order sets the passes it runs.
        const auto result = editor_.effects.add_fx_step(vecto::core::Uuid{item.data(Qt::UserRole + 2).toString().toStdString()},
                                                        vecto::core::Uuid{item.data(Qt::UserRole + 3).toString().toStdString()});
        if (!result.ok) show_warning(QString::fromStdString(result.message));
        else { canvas_->submit_scene(); sync_panels(); }
        return;
      }
      if (row_kind == QStringLiteral("appearance-effect")) {
        const vecto::core::EffectSelection clicked{
            vecto::core::Uuid{item.data(Qt::UserRole + 2).toString().toStdString()},
            vecto::core::Uuid{item.data(Qt::UserRole).toString().toStdString()}};
        std::vector<vecto::core::EffectSelection> effects;
        for (const auto& selected : object_manager_->tree()->selectionModel()->selectedRows())
          if (selected.data(Qt::UserRole + 1).toString() == QStringLiteral("appearance-effect"))
            effects.push_back({vecto::core::Uuid{selected.data(Qt::UserRole + 2).toString().toStdString()},
                               vecto::core::Uuid{selected.data(Qt::UserRole).toString().toStdString()}});
        const auto effect = object_manager_->tree()->selectionModel()->isSelected(item) ? std::optional{clicked} :
            effects.empty() ? std::nullopt : std::optional{effects.front()};
        const auto result = editor_.session.select_effect(effect);
        if (!result.ok) {
          show_status(QString::fromStdString(result.message));
        } else {
          // An FX Graph row switches an open Node Graph to its graph, like a graph tag.
          if (const auto* entries = effect ? editor_.session.document().effects.effect_entries(effect->definition) : nullptr) {
            const auto found = std::ranges::find(*entries, effect->effect, &vecto::core::EffectEntry::id);
            if (found != entries->end() && found->type == vecto::core::EffectType::fx_graph && node_graph_show())
              node_graph_show()(vecto::core::NodeGraphRef{effect->definition, effect->effect});
          }
          workspace_.active_panel = vecto::application::Panel::attributes;
          // Record the effect in the tree's change tracker; otherwise reselecting its owner
          // matches the stale snapshot and leaves the press-highlighted FX row selected.
          object_manager_->tree()->syncRows();
          attributes_panel_->appearance_attributes()->refresh_effect_selection(effects);
          attributes_panel_->configure_attribute_tabs();
          creation_actions_->sync_selection();
          // Selecting an FX selects the object wearing it; its keys belong in the
          // timeline, trackbar and F-curve editor at once.
          if (timeline_) timeline_->sync(nullptr, false);
          #ifdef _WIN32
          canvas_->set_defer_overlay_submit(true);  // panels flush before the canvas frame
          #endif
          canvas_->update_overlays();
          #ifdef _WIN32
          canvas_->set_defer_overlay_submit(false);
          #endif
        }
        return;
      }
      if (row_kind == QStringLiteral("style-tag")) {
        object_manager_->tree()->setExpanded(item, true);
        (void)editor_.session.select_effect(std::nullopt);
        const auto* tag = editor_.session.document().appearance.find_style_tag(vecto::core::Uuid{item.data(Qt::UserRole).toString().toStdString()});
        if (tag && editor_.session.selection().primary != tag->owner)
          (void)editor_.session.select(tag->owner, vecto::core::SelectionGesture::replace);
        attributes_panel_->configure_attribute_tabs();
        attributes_panel_->appearance_attributes()->refresh();
        if (timeline_) timeline_->sync(nullptr, false);  // the tag's owner may now be selected
        #ifdef _WIN32
        canvas_->set_defer_overlay_submit(true);  // panels flush before the canvas frame
        #endif
        canvas_->update_overlays();
        #ifdef _WIN32
        canvas_->set_defer_overlay_submit(false);
        #endif
      }
      if (row_kind == QStringLiteral("style-tag") ||
          row_kind == QStringLiteral("appearance-entry") ||
          row_kind == QStringLiteral("appearance-warning")) {
        attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->appearance_attributes());
        workspace_.active_panel = vecto::application::Panel::attributes;
        creation_actions_->sync_selection();
        return;
      }
      if (row_kind == QStringLiteral("artboard")) {
        activate_manager_item(item);
        return;
      }
      const auto id = vecto::core::Uuid{item.data(Qt::UserRole).toString().toStdString()};
      if (editor_.session.text_edit() && editor_.session.text_edit()->owner != id) {
        const auto finished = canvas_->finish_text_edit_for_external_action();
        if (!finished.ok) {
          show_status(QString::fromStdString(finished.message));
          return;
        }
      }
      const auto modifiers = QApplication::keyboardModifiers();
      const auto gesture = modifiers.testFlag(Qt::ShiftModifier) ? vecto::core::SelectionGesture::range :
          modifiers.testFlag(Qt::ControlModifier) ? vecto::core::SelectionGesture::toggle :
          vecto::core::SelectionGesture::replace;
      const auto result = editor_.session.select(id, gesture);
      if (!result.ok) show_warning(QString::fromStdString(result.message));
      else { canvas_->submit_scene(); sync_panels(); }
    });
