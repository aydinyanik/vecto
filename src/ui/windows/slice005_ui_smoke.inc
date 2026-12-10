  // finish_smoke() runs from a separate 700 ms timer. When startup is slow,
  // the processEvents() calls below deliver that overdue timer in the middle
  // of this smoke, and finish_smoke() reports before the contract is set.
  // finish_smoke() therefore waits for this smoke and is re-posted at its end.
  bool slice005_smoke_scheduled_{};
  bool slice005_smoke_finished_{};
  bool slice005_finish_pending_{};

  // True when finish_smoke() must wait; it then runs once the smoke completes.
  bool defer_finish_for_slice005_smoke() {
    if (!slice005_smoke_scheduled_ || slice005_smoke_finished_) return false;
    slice005_finish_pending_ = true;
    return true;
  }

  void schedule_slice005_appearance_smoke(const vecto::core::Uuid& owner) {
    slice005_smoke_scheduled_ = true;
    QTimer::singleShot(0, this, [this, owner] {
      // Compact entry summary for diagnostics: F/S per Fill/Stroke, then 1/0 for enabled.
      const auto describe_entries = [this, owner] {
        QString text;
        const auto* appearance = editor_.session.document().appearance.appearance_of(owner);
        if (!appearance) return QStringLiteral("none");
        for (const auto& entry : appearance->base_entries) {
          text += entry.kind == vecto::core::AppearanceEntryKind::stroke ? QLatin1Char('S')
              : entry.kind == vecto::core::AppearanceEntryKind::fill ? QLatin1Char('F') : QLatin1Char('?');
          text += entry.enabled ? QLatin1Char('1') : QLatin1Char('0');
        }
        return text.isEmpty() ? QStringLiteral("empty") : text;
      };
      // This smoke restyles the owner and wraps it in a Bend. Its edits are undone
      // at the end so the slice004 nested Boolean smoke that follows in the same
      // run sees its own scene.
      const auto history_before_smoke = editor_.session.undo_size();
      const auto* before = editor_.session.document().appearance.appearance_of(owner);
      const auto before_count = before ? before->base_entries.size() : 0;
      QStringList toggle_trace{describe_entries()};
      auto* stroke_enabled = findChild<QCheckBox*>(QStringLiteral("StrokeAppearanceEnabled"));
      if (stroke_enabled) {
        toggle_trace.push_back(QStringLiteral("state=%1 enabled=%2 visible=%3")
            .arg(static_cast<int>(stroke_enabled->checkState()))
            .arg(static_cast<int>(stroke_enabled->isEnabled()))
            .arg(static_cast<int>(stroke_enabled->isVisible())));
      }
      // Inspector pages refresh only while current, and startup leaves another
      // tab open: show Appearance so its rows describe the selected owner. The
      // previous tab is restored at the end for the smokes that follow.
      const QPointer<QWidget> previous_tab = attributes_panel_->tabs()->currentWidget();
      if (auto* appearance = attributes_panel_->appearance_attributes()) {
        attributes_panel_->tabs()->setCurrentWidget(appearance);
        QApplication::processEvents();
        appearance->refresh();
      }
      auto* rows = attributes_panel_->appearance_attributes()
          ? attributes_panel_->appearance_attributes()->findChild<QListWidget*>(QStringLiteral("AppearanceUnifiedRows"))
          : nullptr;
      if (rows && rows->count() != 0) rows->setCurrentRow(0);
      // The quick toggle applies its state change from a queued call
      // (AppearanceQuickControl). This smoke itself runs inside a queued call,
      // so pump until the document reflects the click instead of assuming one
      // processEvents() delivers it.
      const auto click_stroke_toggle = [&] {
        if (!stroke_enabled) return;
        const QString entries_before = describe_entries();
        stroke_enabled->click();
        QElapsedTimer waited;
        waited.start();
        do {
          QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
          QApplication::processEvents();
        } while (describe_entries() == entries_before && waited.elapsed() < 500);
        toggle_trace.push_back(QStringLiteral("%1(state=%2)")
            .arg(describe_entries())
            .arg(static_cast<int>(stroke_enabled->checkState())));
      };
      click_stroke_toggle();
      const auto* created_appearance = editor_.session.document().appearance.appearance_of(owner);
      const bool created_enabled = created_appearance && !created_appearance->base_entries.empty() &&
          created_appearance->base_entries.back().enabled;
      click_stroke_toggle();
      const auto* disabled_appearance = editor_.session.document().appearance.appearance_of(owner);
      const bool toggled_disabled = disabled_appearance &&
          !disabled_appearance->base_entries.back().enabled;
      if (disabled_appearance) {
        vecto::core::AppearanceProperties zero_width; zero_width.stroke_width = 0.0;
        (void)editor_.appearance.set_appearance_properties(
            {{{vecto::core::AppearanceOwnerKind::base, owner},
              disabled_appearance->base_entries.back().id}}, zero_width);
        sync_panels();
      }
      click_stroke_toggle();
      const auto* enabled_appearance = editor_.session.document().appearance.appearance_of(owner);
      const bool default_width = enabled_appearance &&
          enabled_appearance->base_entries.back().stroke_width == 3.0;
      if (enabled_appearance && !enabled_appearance->base_entries.empty()) {
        toggle_trace.push_back(QStringLiteral("last_width=%1")
            .arg(enabled_appearance->base_entries.back().stroke_width));
      }
      QListWidgetItem* stroke_row{};
      for (int index = 0; rows && index < rows->count(); ++index) {
        auto* candidate = rows->item(index);
        if (candidate->data(Qt::UserRole).toString() == QStringLiteral("entry") &&
            candidate->data(Qt::UserRole + 6).toInt() ==
                static_cast<int>(vecto::core::AppearanceEntryKind::stroke)) {
          stroke_row = candidate;
          break;
        }
      }
      if (rows && stroke_row) rows->setCurrentItem(stroke_row);
      const QString selected_stroke_id = stroke_row
          ? stroke_row->data(Qt::UserRole + 3).toString() : QString{};
      vecto::core::AppearanceProperties smoke_width;
      smoke_width.stroke_width = 9.0;
      const auto width_result = selected_stroke_id.isEmpty()
          ? vecto::core::ActionResult{false, "missing Stroke row"}
          : editor_.appearance.set_appearance_properties(
                {{{vecto::core::AppearanceOwnerKind::base, owner},
                  vecto::core::Uuid(selected_stroke_id.toStdString())}}, smoke_width);
      attributes_panel_->appearance_attributes()->refresh();
      QApplication::processEvents();
      const bool stroke_selection_survived_edit = rows && rows->currentItem() &&
          rows->currentItem()->data(Qt::UserRole + 3).toString() == selected_stroke_id;
      const auto* edited_appearance = editor_.session.document().appearance.appearance_of(owner);
      const auto edited_stroke = edited_appearance
          ? std::ranges::find(edited_appearance->base_entries, selected_stroke_id.toStdString(),
                              [](const vecto::core::AppearanceEntry& entry) {
                                return entry.id.text();
                              })
          : std::vector<vecto::core::AppearanceEntry>::const_iterator{};
      const bool width_edited = width_result.ok && edited_appearance &&
          edited_stroke != edited_appearance->base_entries.end() && edited_stroke->stroke_width == 9.0;
      const auto style = editor_.styles.add_style_tag(owner);
      auto* stroke_settings = findChild<QAbstractButton*>(
          QStringLiteral("StrokeAppearanceSettings"));
      if (stroke_settings) stroke_settings->click();
      QApplication::processEvents();
      auto* settings_popover = findChild<QFrame*>(
          QStringLiteral("AppearanceSettingsPopover"));
      // The popover hosts its own appearance controls; Stroke settings select
      // the Stroke row there (Slice005Controls::select_kind), not in the
      // Attributes panel's list.
      auto* popover_rows = settings_popover
          ? settings_popover->findChild<QListWidget*>(QStringLiteral("AppearanceUnifiedRows"))
          : nullptr;
      const bool stroke_settings_isolated = popover_rows &&
          popover_rows->selectedItems().size() == 1 &&
          popover_rows->selectedItems().front()->data(Qt::UserRole + 6).toInt() ==
              static_cast<int>(vecto::core::AppearanceEntryKind::stroke);
      auto* popover_width = settings_popover
          ? settings_popover->findChild<QDoubleSpinBox*>(QStringLiteral("StrokeWidthField"))
          : nullptr;
      const auto gesture_history = editor_.session.undo_size();
      if (popover_width) popover_width->setValue(popover_width->value() + 1.0);
      const bool appearance_gesture_streamed = popover_width && editor_.session.transaction_active() &&
          settings_popover->isVisible();
      if (popover_width)
        QMetaObject::invokeMethod(popover_width, "editingFinished", Qt::DirectConnection);
      QApplication::processEvents();
      const bool appearance_gesture_committed = !editor_.session.transaction_active() &&
          settings_popover && settings_popover->isVisible() &&
          editor_.session.undo_size() == gesture_history + 1;
      auto* settings_scroll = settings_popover
          ? settings_popover->findChild<QScrollArea*>(QStringLiteral("AppearanceSettingsScroll"))
          : nullptr;
      const int preserved_scroll = settings_scroll
          ? std::min(37, settings_scroll->verticalScrollBar()->maximum()) : 0;
      if (settings_scroll) settings_scroll->verticalScrollBar()->setValue(preserved_scroll);
      // A selected Stroke row shows its opacity in the shared appearance compositing row
      // (Slice005Controls); EffectOpacityField belongs to FX entries only.
      auto* popover_opacity = settings_popover
          ? settings_popover->findChild<QDoubleSpinBox*>(QStringLiteral("AppearanceOpacityField"))
          : nullptr;
      const auto opacity_history = editor_.session.undo_size();
      if (popover_opacity) popover_opacity->setValue(42.0);
      const bool opacity_streamed = popover_opacity && editor_.session.transaction_active();
      if (popover_opacity)
        QMetaObject::invokeMethod(popover_opacity, "editingFinished", Qt::DirectConnection);
      QApplication::processEvents();
      const auto* opacity_appearance = editor_.session.document().appearance.appearance_of(owner);
      const auto opacity_entry = opacity_appearance
          ? std::ranges::find(opacity_appearance->base_entries, selected_stroke_id.toStdString(),
                              [](const vecto::core::AppearanceEntry& entry) {
                                return entry.id.text();
                              })
          : std::vector<vecto::core::AppearanceEntry>::const_iterator{};
      const bool opacity_committed = opacity_streamed && !editor_.session.transaction_active() &&
          opacity_appearance && opacity_entry != opacity_appearance->base_entries.end() &&
          std::abs(opacity_entry->opacity - 0.42) < 1.0e-9 &&
          editor_.session.undo_size() == opacity_history + 1;
      if (!opacity_committed) {
        std::fprintf(stderr,
            "slice005 opacity: field=%d streamed=%d transaction=%d entry=%d value=%.4f undo=%d\n",
            popover_opacity != nullptr, opacity_streamed, editor_.session.transaction_active(),
            opacity_appearance && opacity_entry != opacity_appearance->base_entries.end(),
            opacity_appearance && opacity_entry != opacity_appearance->base_entries.end()
                ? opacity_entry->opacity : -1.0,
            static_cast<int>(editor_.session.undo_size() - opacity_history));
      }
      QApplication::sendPostedEvents();
      QApplication::processEvents();
      const bool scroll_position_preserved = settings_scroll &&
          settings_scroll->verticalScrollBar()->value() == preserved_scroll &&
          settings_scroll->verticalScrollBar()->width() <= 6;
      auto* dash_add = settings_popover
          ? settings_popover->findChild<QPushButton*>(QStringLiteral("StrokeDashPatternAdd"))
          : nullptr;
      if (dash_add) dash_add->click();
      QApplication::processEvents();
      auto* dash_value_base = settings_popover
          ? settings_popover->findChild<QDoubleSpinBox*>(
                QStringLiteral("StrokeDashPatternValue0"))
          : nullptr;
      auto* dash_value = dynamic_cast<vecto::ui::ScrubbableDoubleSpinBox*>(dash_value_base);
      // Dash pattern fields are numbered in place ("1", "2", ...), with no separate label row.
      const bool dash_fields_are_compact = dash_value &&
          dash_value->fieldLabel() == QStringLiteral("1") && dash_value->height() == 34;
      if (!dash_fields_are_compact) {
        std::fprintf(stderr, "slice005 dash field: add=%d field=%d scrub=%d label=\"%s\" height=%d\n",
                     dash_add != nullptr, dash_value_base != nullptr, dash_value != nullptr,
                     dash_value ? qPrintable(dash_value->fieldLabel()) : "",
                     dash_value ? dash_value->height() : -1);
      }
      const auto dash_history = editor_.session.undo_size();
      if (dash_value) dash_value->setValue(9.0);
      const bool dash_gesture_streamed = dash_value && editor_.session.transaction_active();
      if (dash_value)
        QMetaObject::invokeMethod(dash_value, "editingFinished", Qt::DirectConnection);
      QApplication::processEvents();
      const bool dash_gesture_committed = !editor_.session.transaction_active() &&
          editor_.session.undo_size() == dash_history + 1;
      const auto* appearance = editor_.session.document().appearance.appearance_of(owner);
      const bool row_interactions = rows &&
          rows->dragDropMode() == QAbstractItemView::InternalMove && rows->dragEnabled() &&
          rows->showDropIndicator() && rows->contextMenuPolicy() == Qt::CustomContextMenu;
      const auto* fill_color_field = findChild<QWidget*>(
          QStringLiteral("FillPopoverColorSampler"));
      const auto* stroke_color_field = findChild<QWidget*>(
          QStringLiteral("StrokePopoverColorSampler"));
      const bool compact_color_fields = fill_color_field && stroke_color_field &&
          fill_color_field->height() == 34 && stroke_color_field->height() == 34 &&
          findChild<QWidget*>(QStringLiteral("FillPopoverColorSamplerSwatch")) &&
          findChild<QWidget*>(QStringLiteral("StrokePopoverColorSamplerSwatch"));
      QStringList inline_row_commands;
      if (attributes_panel_->appearance_attributes()) {
        for (const auto* button : attributes_panel_->appearance_attributes()->findChildren<QPushButton*>()) {
          // The Freeform gradient point editor's own Delete button removes
          // gradient points, not appearance rows.
          const bool freeform_points = button->parentWidget() &&
              button->parentWidget()->findChild<QListWidget*>(
                  QStringLiteral("FreeformGradientPoints"), Qt::FindDirectChildrenOnly);
          if (freeform_points) continue;
          const auto text = button->text();
          if (text == QStringLiteral("Duplicate") || text == QStringLiteral("Up") ||
              text == QStringLiteral("Down") || text == QStringLiteral("Delete") ||
              text == QStringLiteral("Delete Style"))
            inline_row_commands.push_back(button->objectName() + QLatin1Char(':') + text);
        }
      }
      const bool inline_row_commands_removed =
          attributes_panel_->appearance_attributes() && inline_row_commands.isEmpty();
      if (!inline_row_commands_removed) {
        std::fprintf(stderr, "slice005 inline row commands: panel=%d buttons=[%s]\n",
                     attributes_panel_->appearance_attributes() != nullptr,
                     qPrintable(inline_row_commands.join(QStringLiteral(","))));
      }
      // AppearanceSettingsPopover::fitToContent: at least 360 px wide, widened to
      // its content and bounded by the window with an 8 px margin on each side.
      const QWidget* popover_host = settings_popover ? settings_popover->parentWidget() : nullptr;
      const bool popover_fits_window = settings_popover && popover_host &&
          settings_popover->width() >= 360 &&
          settings_popover->width() <= std::max(360, popover_host->width() - 16) &&
          settings_popover->height() >= 120 &&
          settings_popover->height() <= std::max(120, popover_host->height() - 16);
      const bool width_field_unclipped = popover_width &&
          popover_width->width() >= popover_width->minimumSizeHint().width();
      const bool compact_settings_popover = settings_popover && !settings_popover->isWindow() &&
          popover_fits_window && width_field_unclipped && scroll_position_preserved &&
          std::ranges::none_of(settings_popover->findChildren<QLabel*>(),
              [](const QLabel* label) {
                return label->text().contains(QStringLiteral("top to bottom"),
                                              Qt::CaseInsensitive);
              });
      if (!compact_settings_popover || !stroke_settings_isolated) {
        std::fprintf(stderr,
            "slice005 settings popover: button=%d popover=%d window=%d size=%dx%d visible=%d "
            "host=%dx%d fits=%d width_field=%d width_field_width=%d/%d scroll=%d "
            "scroll_value=%d/%d scrollbar_width=%d popover_rows=%d popover_selected=%d "
            "panel_selected=%d\n",
            stroke_settings != nullptr, settings_popover != nullptr,
            settings_popover && settings_popover->isWindow(),
            settings_popover ? settings_popover->width() : -1,
            settings_popover ? settings_popover->height() : -1,
            settings_popover && settings_popover->isVisible(),
            popover_host ? popover_host->width() : -1, popover_host ? popover_host->height() : -1,
            popover_fits_window, popover_width != nullptr,
            popover_width ? popover_width->width() : -1,
            popover_width ? popover_width->minimumSizeHint().width() : -1,
            settings_scroll != nullptr,
            settings_scroll ? settings_scroll->verticalScrollBar()->value() : -1, preserved_scroll,
            settings_scroll ? settings_scroll->verticalScrollBar()->width() : -1,
            popover_rows != nullptr,
            popover_rows ? static_cast<int>(popover_rows->selectedItems().size()) : -1,
            rows ? static_cast<int>(rows->selectedItems().size()) : -1);
      }
      const bool settings_widgets =
          findChild<QPushButton*>(QStringLiteral("AppearanceAddFill")) &&
          findChild<QPushButton*>(QStringLiteral("AppearanceAddStroke")) &&
          findChild<QToolButton*>(QStringLiteral("AppearanceAddFx")) &&
          findChild<QComboBox*>(QStringLiteral("StrokeAlignmentField")) &&
          findChild<QDoubleSpinBox*>(QStringLiteral("StrokeWidthField")) &&
          findChild<QDoubleSpinBox*>(QStringLiteral("StrokeMiterField")) &&
          findChild<QComboBox*>(QStringLiteral("StrokeCapField")) &&
          findChild<QComboBox*>(QStringLiteral("StrokeJoinField")) &&
          findChild<QWidget*>(QStringLiteral("StrokeDashPatternGroup")) &&
          findChild<QPushButton*>(QStringLiteral("StrokeDashPatternRemove")) &&
          findChild<QPushButton*>(QStringLiteral("StrokeDashPatternAdd")) &&
          findChild<QWidget*>(QStringLiteral("FillPopoverColorSampler")) &&
          findChild<QWidget*>(QStringLiteral("StrokePopoverColorSampler")) &&
          findChild<QDoubleSpinBox*>(QStringLiteral("StrokeDashOffsetField")) &&
          findChild<QDoubleSpinBox*>(QStringLiteral("StrokePressureInfluenceField")) &&
          findChild<QPushButton*>(QStringLiteral("ResetStrokeWidthProfileButton")) &&
          findChild<QPushButton*>(QStringLiteral("ExpandStrokeButton")) &&
          findChild<QListWidget*>(QStringLiteral("AppearanceUnifiedRows"));
      const bool settings_popover_visible = settings_popover && settings_popover->isVisible();
      auto* quick_fill_sampler = dynamic_cast<AppearanceColorSampler*>(
          findChild<QWidget*>(QStringLiteral("FillAppearanceColorSampler")));
      if (quick_fill_sampler) {
        const QPointF point = quick_fill_sampler->rect().center();
        const QPointF global = quick_fill_sampler->mapToGlobal(point.toPoint());
        QMouseEvent press(QEvent::MouseButtonPress, point, global,
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(quick_fill_sampler, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, point, global,
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(quick_fill_sampler, &release);
      }
      QApplication::processEvents();
      const bool quick_fill_picker_opened = quick_fields_->color_picker() && quick_fields_->color_picker()->isVisible();
      if (quick_fields_->color_picker() && quick_fields_->color_picker()->isVisible()) quick_fields_->color_picker()->hide();
      if (appearance_settings_popover_) appearance_settings_popover_->hide();
      const bool nested_selection = editor_.session.set_selection(owner).ok &&
          editor_.creation.create_bend(vecto::core::CreationMode::parent).ok &&
          editor_.session.set_selection(owner).ok;
      sync_panels();
      QApplication::processEvents();
      auto* quick_width = findChild<QDoubleSpinBox*>(QStringLiteral("ActiveStrokeWidth"));
      const auto* nested_before = editor_.session.document().appearance.appearance_of(owner);
      const auto nested_stroke_before = nested_before
          ? std::ranges::find(nested_before->base_entries, selected_stroke_id.toStdString(),
                              [](const vecto::core::AppearanceEntry& entry) {
                                return entry.id.text();
                              })
          : std::vector<vecto::core::AppearanceEntry>::const_iterator{};
      const double nested_width_before = nested_before &&
          nested_stroke_before != nested_before->base_entries.end()
              ? nested_stroke_before->stroke_width : -1.0;
      const bool nested_width_displayed = nested_selection && quick_width &&
          std::abs(quick_width->value() - nested_width_before) <= 1.0e-9 &&
          quick_fields_->fill()->isVisible() && quick_fields_->stroke()->isVisible();
      const auto nested_history = editor_.session.undo_size();
      if (quick_width) quick_width->setValue(nested_width_before + 2.0);
      if (quick_width)
        QMetaObject::invokeMethod(quick_width, "editingFinished", Qt::DirectConnection);
      QApplication::processEvents();
      const auto* nested_after = editor_.session.document().appearance.appearance_of(owner);
      const auto nested_stroke_after = nested_after
          ? std::ranges::find(nested_after->base_entries, selected_stroke_id.toStdString(),
                              [](const vecto::core::AppearanceEntry& entry) {
                                return entry.id.text();
                              })
          : std::vector<vecto::core::AppearanceEntry>::const_iterator{};
      const bool nested_width_edited = nested_after &&
          nested_stroke_after != nested_after->base_entries.end() &&
          nested_stroke_after->stroke_width == nested_width_before + 2.0 &&
          !editor_.session.transaction_active() && editor_.session.undo_size() >= nested_history + 1;
      const auto* final_appearance = editor_.session.document().appearance.appearance_of(owner);
      slice005_contract_passed_ = quick_fill_picker_opened && rows && stroke_enabled &&
          created_enabled && toggled_disabled && style.ok && final_appearance &&
          final_appearance->base_entries.size() == before_count + 1 &&
          final_appearance->base_entries.back().kind == vecto::core::AppearanceEntryKind::stroke &&
          default_width && width_edited && stroke_selection_survived_edit &&
          row_interactions && inline_row_commands_removed &&
          compact_color_fields &&
          !final_appearance->style_tags.empty() && stroke_settings && settings_popover &&
          stroke_settings_isolated && compact_settings_popover &&
          settings_popover_visible && appearance_gesture_streamed &&
          appearance_gesture_committed && opacity_committed && dash_fields_are_compact &&
          dash_gesture_streamed && dash_gesture_committed && settings_widgets &&
          nested_width_displayed && nested_width_edited;
      if (!slice005_contract_passed_) std::fprintf(stderr,
          "slice005 contract: quick-picker=%d rows=%d toggle=%d/%d/%d width=%d selection=%d "
          "style=%d row=%d inline=%d color=%d popover=%d isolated=%d gesture=%d/%d "
          "opacity=%d dash=%d/%d/%d widgets=%d nested-width=%d/%d\n",
          quick_fill_picker_opened, rows != nullptr, created_enabled, toggled_disabled,
          default_width, width_edited, stroke_selection_survived_edit, style.ok,
          row_interactions, inline_row_commands_removed, compact_color_fields,
          compact_settings_popover, stroke_settings_isolated,
          appearance_gesture_streamed, appearance_gesture_committed,
          opacity_committed, dash_fields_are_compact, dash_gesture_streamed,
          dash_gesture_committed, settings_widgets, nested_width_displayed,
          nested_width_edited);
      if (!slice005_contract_passed_) std::fprintf(stderr,
          "slice005 contract: final-appearance=%d entries=%zu expected=%zu last-stroke=%d "
          "style-tags=%d stroke-settings=%d settings-popover=%d settings-popover-visible=%d\n",
          final_appearance != nullptr,
          final_appearance ? final_appearance->base_entries.size() : std::size_t{},
          before_count + 1,
          final_appearance && !final_appearance->base_entries.empty() &&
              final_appearance->base_entries.back().kind == vecto::core::AppearanceEntryKind::stroke,
          final_appearance && !final_appearance->style_tags.empty(),
          stroke_settings != nullptr, settings_popover != nullptr, settings_popover_visible);
      if (!created_enabled || !toggled_disabled || !default_width) {
        std::fprintf(stderr, "slice005 stroke toggle trace: %s\n",
                     qPrintable(toggle_trace.join(QStringLiteral(" -> "))));
      }
      while (editor_.session.undo_size() > history_before_smoke && editor_.session.undo().ok) {}
      sync_panels();
      if (previous_tab) attributes_panel_->tabs()->setCurrentWidget(previous_tab);
      QApplication::processEvents();
      slice005_smoke_finished_ = true;
      if (slice005_finish_pending_) QTimer::singleShot(0, this, [this] { finish_smoke(); });
    });
  }
