  void setup_slice011_smoke() {
    dispatch(vecto::core::CommandId::create_rectangle);
    (void)editor_.creation.create_cloner(vecto::core::CreationMode::parent);
    (void)editor_.fields.create_effector(vecto::core::EffectorKind::plain,
                                  vecto::core::CreationMode::child);
    (void)editor_.fields.create_field(vecto::core::FieldKind::linear,
                               vecto::core::CreationMode::child);
  }

  bool exercise_slice011_effector_field_contract() {
    // The inspector's "Create new" choices follow the Create menu catalog order. The
    // Create menu names say "<name> Field" / "<name> Effector"; the Field choice list
    // shows the bare name and only the kinds the owner accepts, so compare both
    // against the catalog name instead of against each other.
    const auto choices_match = [](QComboBox* combo, const auto& actions,
                                  const auto& catalog, bool complete) {
      if (!combo || actions.size() != catalog.size() || combo->count() == 0) return false;
      if (complete && combo->count() != static_cast<int>(catalog.size())) return false;
      std::size_t entry = 0;
      for (int item = 0; item < combo->count(); ++item) {
        const int kind = combo->itemData(item).toInt();
        while (entry < catalog.size() && static_cast<int>(catalog[entry].kind) != kind) ++entry;
        if (entry == catalog.size()) return false;
        const QString name = QString::fromLatin1(catalog[entry].name);
        if (!actions[entry] || !actions[entry]->text().startsWith(name) ||
            !combo->itemText(item).startsWith(name))
          return false;
        ++entry;
      }
      return true;
    };
    if (editor_.session.document().effectors().empty() || editor_.session.document().fields().empty() ||
        editor_.session.document().generate_modifiers().empty()) return false;
    const auto effector_id = editor_.session.document().effectors().front().id;
    const auto field_id = editor_.session.document().fields().front().id;
    const auto cloner = std::ranges::find_if(editor_.session.document().generate_modifiers(),
        [](const auto& value) { return value.kind == vecto::core::GenerateModifierKind::cloner; });
    if (cloner == editor_.session.document().generate_modifiers().end()) return false;
    const auto cloner_id = cloner->id;
    const auto* effector = editor_.session.document().find_effector(effector_id);
    const bool menus = findChild<QAction*>(QStringLiteral("CreatePlainEffector")) &&
        findChild<QAction*>(QStringLiteral("CreateSplineEffector")) &&
        findChild<QAction*>(QStringLiteral("CreateDeleteEffector")) &&
        findChild<QAction*>(QStringLiteral("CreateLinearField")) &&
        findChild<QAction*>(QStringLiteral("CreateRandomField"));
    const bool assignments = effector && cloner->cloner_effectors.size() == 1 &&
        cloner->cloner_effectors.front().effector_id == effector_id &&
        effector->fields.size() == 1 && effector->fields.front().field_id == field_id;
    (void)editor_.session.set_selection({field_id}, field_id); sync_panels();
    QStringList field_labels;
    for (int index = 0; index < attributes_panel_->tabs()->count(); ++index)
      field_labels.push_back(attributes_panel_->tabs()->tabText(index));
    const bool field_handles = canvas_->field_parameter_handle_geometry(0).has_value() &&
        canvas_->field_parameter_handle_geometry(1).has_value() &&
        canvas_->field_parameter_handle_geometry(2).has_value();
    const bool field_object_shown =
        attributes_panel_->object_attributes()->currentWidget() == attributes_panel_->field_object_page();
    // The remap profile editor is a plain section widget with a group title, not a QGroupBox.
    const bool field_profile_rows =
        findChild<QWidget*>(QStringLiteral("ProfileEditor_remap")) != nullptr &&
        findChild<QWidget*>(QStringLiteral("SplineProfileCurve_remap")) != nullptr &&
        findChild<QDoubleSpinBox*>(QStringLiteral("ProfileScrub")) == nullptr;
    const bool field_width_row =
        findChild<QWidget*>(QStringLiteral("EffectorFieldScrub_field.size.x")) != nullptr;
    const bool field_page = field_object_shown && field_labels.contains(QStringLiteral("Remap")) &&
        field_handles && field_profile_rows && field_width_row;
    if (!field_page) {
      std::fprintf(stderr,
          "Slice 011 Field page: object_page=%d tabs=[%s] handles=%d profile=%d width=%d\n",
          field_object_shown, qPrintable(field_labels.join(QStringLiteral(","))), field_handles,
          field_profile_rows, field_width_row);
    }
    attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->field_remap_controls());
    QCoreApplication::processEvents();
    auto* curve = static_cast<SplineProfileEditor*>(
        findChild<QWidget*>(QStringLiteral("SplineProfileCurve_remap")));
    bool endpoint_selection_persists = curve != nullptr;
    const auto endpoint_id = editor_.session.document().find_field(field_id)->remap.back().id;
    if (curve) {
      const QPointF endpoint(curve->width() - 12.0, 12.0);
      QMouseEvent press(QEvent::MouseButtonPress, endpoint,
          curve->mapToGlobal(endpoint.toPoint()), Qt::LeftButton, Qt::LeftButton,
          Qt::NoModifier);
      QApplication::sendEvent(curve, &press);
      QMouseEvent release(QEvent::MouseButtonRelease, endpoint,
          curve->mapToGlobal(endpoint.toPoint()), Qt::LeftButton, Qt::NoButton,
          Qt::NoModifier);
      QApplication::sendEvent(curve, &release);
      QCoreApplication::processEvents();
      curve = static_cast<SplineProfileEditor*>(
          findChild<QWidget*>(QStringLiteral("SplineProfileCurve_remap")));
      endpoint_selection_persists = curve &&
          std::ranges::find(curve->selected_point_ids(), endpoint_id) !=
              curve->selected_point_ids().end();
    }
    bool all_field_handles = field_handles && endpoint_selection_persists;
    if (!endpoint_selection_persists)
      std::fprintf(stderr, "Slice 011 remap endpoint selection did not persist: curve=%d\n", curve != nullptr);
    constexpr std::array<vecto::core::FieldKind, 6> additional_fields{
        vecto::core::FieldKind::radial, vecto::core::FieldKind::ellipse,
        vecto::core::FieldKind::rectangle, vecto::core::FieldKind::path,
        vecto::core::FieldKind::noise, vecto::core::FieldKind::random};
    // Position, size handles and rotation (product_canvas_handle_hit.cpp): an
    // Ellipse adds a compound size corner to its width and height handles.
    constexpr std::array<std::size_t, 6> expected_handles{3, 5, 4, 2, 4, 2};
    for (std::size_t kind = 0; kind < additional_fields.size(); ++kind) {
      const bool created = editor_.fields.create_field(additional_fields[kind]).ok;
      sync_panels();
      std::size_t shown_handles = 0;
      while (shown_handles < 16 && canvas_->field_parameter_handle_geometry(shown_handles))
        ++shown_handles;
      if (!created || shown_handles != expected_handles[kind]) {
        std::fprintf(stderr, "Slice 011 Field handles: kind=%d created=%d handles=%zu expected=%zu\n",
                     static_cast<int>(additional_fields[kind]), created, shown_handles,
                     expected_handles[kind]);
        all_field_handles = false;
      }
    }
    (void)editor_.session.set_selection({effector_id}, effector_id); sync_panels();
    // Some attribute tabs are icon-only; name them by tooltip or page object name.
    const auto tab_names = [this] {
      QStringList names;
      auto* tabs = attributes_panel_->tabs();
      for (int index = 0; index < tabs->count(); ++index) {
        QString name = tabs->tabText(index);
        if (name.isEmpty()) name = tabs->tabToolTip(index);
        if (name.isEmpty() && tabs->widget(index)) name = tabs->widget(index)->objectName();
        names.push_back(name);
      }
      return names;
    };
    QStringList labels = tab_names();
    const bool fields_tab =
        attributes_panel_->tabs()->indexOf(attributes_panel_->field_attributes()) >= 0;
    const bool effector_object_shown =
        attributes_panel_->object_attributes()->currentWidget() == attributes_panel_->effector_object_page();
    // Inactive attribute tabs build their pages on activation
    // (AttributesPanel::refresh_panel), so open the Fields tab to read its
    // "Create new" choices, then return to the Object tab.
    attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->field_attributes());
    QCoreApplication::processEvents();
    auto* field_kind = attributes_panel_->field_attributes()->findChild<QComboBox*>(
        QStringLiteral("CreateFieldType"));
    const bool field_choices =
        choices_match(field_kind, creation_actions_->field_actions(), kFieldCreationCatalog, false);
    const int field_choice_count = field_kind ? field_kind->count() : -1;
    attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());
    QCoreApplication::processEvents();
    auto* effector_x_scrub = findChild<QWidget*>(
        QStringLiteral("EffectorFieldScrub_effector.position.x"));
    auto* effector_x = effector_x_scrub
        ? effector_x_scrub->findChild<QDoubleSpinBox*>() : nullptr;
    const bool has_transform_space = std::ranges::any_of(
        findChildren<QLabel*>(), [](const QLabel* label) {
          return label->text() == QStringLiteral("Transform Space");
        });
    const bool effector_page = effector_object_shown && fields_tab &&
        field_choices && effector_x != nullptr && has_transform_space;
    if (!effector_page) {
      std::fprintf(stderr,
          "Slice 011 Effector page: object_page=%d tabs=[%s] fields_tab=%d field_choices=%d "
          "(%d of %zu) position_x=%d transform_space=%d\n",
          effector_object_shown, qPrintable(labels.join(QStringLiteral(","))), fields_tab,
          field_choices, field_choice_count, kFieldCreationCatalog.size(),
          effector_x != nullptr, has_transform_space);
    }
    attributes_panel_->effector_object_controls()->setFixedHeight(180);
    QCoreApplication::processEvents();
    auto* effector_scroll = attributes_panel_->effector_object_controls()->verticalScrollBar();
    const int scroll_before = effector_scroll ? effector_scroll->maximum() : 0;
    if (effector_scroll) effector_scroll->setValue(scroll_before);
    if (effector_x) {
      effector_x->setValue(25.0);
      QMetaObject::invokeMethod(effector_x, "editingFinished", Qt::DirectConnection);
      QCoreApplication::processEvents();
    }
    const bool scroll_preserved = effector_scroll && scroll_before > 0 &&
        effector_scroll->value() ==
            std::min(scroll_before, effector_scroll->maximum());
    attributes_panel_->effector_object_controls()->setMinimumHeight(0);
    attributes_panel_->effector_object_controls()->setMaximumHeight(QWIDGETSIZE_MAX);
    const auto* edited_effector = editor_.session.document().find_effector(effector_id);
    const bool numeric_route = edited_effector &&
        std::abs(edited_effector->channels.position.x - 25.0) < 1.0e-6;
    (void)editor_.session.set_selection({cloner_id}, cloner_id); sync_panels();
    labels = tab_names();
    // The Cloner's assignments are the shared Effectors attribute tab (AssignmentControls).
    const bool effectors_tab =
        attributes_panel_->tabs()->indexOf(attributes_panel_->effector_attributes()) >= 0;
    const bool remap_hidden = !attributes_panel_->field_remap_controls()->isVisible();
    // Like the Fields tab, the Effectors tab builds its rows when it is opened.
    attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->effector_attributes());
    QCoreApplication::processEvents();
    auto* effector_kind = attributes_panel_->effector_attributes()->findChild<QComboBox*>(
        QStringLiteral("CreateEffectorType"));
    const bool member_pivot = attributes_panel_->effector_attributes()->findChild<QComboBox*>(
        QStringLiteral("EffectorAssignmentMemberPivot")) != nullptr;
    const bool effector_choices = choices_match(
        effector_kind, creation_actions_->effector_actions(), kEffectorCreationCatalog, true);
    const bool cloner_page = effectors_tab && member_pivot && effector_choices && remap_hidden;
    if (!cloner_page) {
      std::fprintf(stderr,
          "Slice 011 Cloner page: tabs=[%s] effectors_tab=%d member_pivot=%d "
          "effector_choices=%d (%d of %zu) remap_hidden=%d\n",
          qPrintable(labels.join(QStringLiteral(","))), effectors_tab, member_pivot, effector_choices,
          effector_kind ? effector_kind->count() : -1, kEffectorCreationCatalog.size(), remap_hidden);
    }
    const auto cloner_world = editor_.session.document().world_matrix(cloner_id);
    const auto cloner_inverse = cloner_world ? inverse(*cloner_world) : std::nullopt;
    const bool effected = cloner_inverse && std::ranges::any_of(
        editor_.frame.scene().items, [&](const auto& item) {
          return std::abs(compose(*cloner_inverse, item.world_matrix).ty) > 1.0e-6;
        });
    bool create_assign_selected = true;
    for (const bool field : {false, true}) {
      const auto owner = field ? effector_id : cloner_id;
      (void)editor_.session.set_selection({owner}, owner); sync_panels();
      auto* controls = field ? attributes_panel_->field_attributes() : attributes_panel_->effector_attributes();
      attributes_panel_->tabs()->setCurrentWidget(controls);
      auto* create = controls->findChild<QPushButton*>(field ? QStringLiteral("CreateAndAssignField")
                                                           : QStringLiteral("CreateAndAssignEffector"));
      const auto before = editor_.session.document();
      const auto history = editor_.session.undo_size();
      if (create && create->isEnabled()) create->click();
      QApplication::processEvents();
      const auto& selection = editor_.session.selection();
      const bool one_step = editor_.session.undo_size() == history + 1;
      const bool no_effect = !editor_.session.selected_effect();
      bool selection_ok{};
      bool page_ok{};
      bool assigned_ok{};
      if (field) {
        // Field Create & Assign refreshes the Fields panel locally: the owner stays
        // selected and the new Field becomes its last layer (fields-effectors.md).
        selection_ok = selection.primary == owner && selection.ordered.size() == 1;
        page_ok = attributes_panel_->tabs()->currentWidget() == controls;
        const auto* assigned = editor_.session.document().find_effector(owner);
        const auto created = assigned && !assigned->fields.empty()
            ? std::optional{assigned->fields.back().field_id} : std::nullopt;
        assigned_ok = created && *created != field_id &&
            editor_.session.document().find_field(*created) != nullptr;
      } else {
        const auto created = selection.primary;
        selection_ok = created && *created != owner && selection.ordered.size() == 1;
        page_ok = attributes_panel_->tabs()->currentWidget() == attributes_panel_->object_attributes() &&
            attributes_panel_->object_attributes()->currentWidget() ==
                attributes_panel_->effector_object_page();
        const auto* assigned = editor_.session.document().find_generate_modifier(owner);
        assigned_ok = created && assigned && !assigned->cloner_effectors.empty() &&
            assigned->cloner_effectors.back().effector_id == *created;
      }
      const bool undone = one_step && editor_.session.undo().ok && editor_.session.document() == before;
      const bool step_passed = create && selection_ok && no_effect && page_ok && assigned_ok && undone;
      if (!step_passed) {
        std::fprintf(stderr,
            "Slice 011 Create & Assign %s: button=%d enabled=%d selection=%d effect_clear=%d "
            "page=%d assigned=%d one_step=%d undone=%d\n",
            field ? "Field" : "Effector", create != nullptr, create && create->isEnabled(),
            selection_ok, no_effect, page_ok, assigned_ok, one_step, undone);
      }
      create_assign_selected &= step_passed;
      sync_panels();
    }
    const bool passed = menus && assignments && field_page && all_field_handles &&
        effector_page && numeric_route && scroll_preserved && cloner_page && effected && create_assign_selected;
    if (!passed) std::fprintf(stderr,
        "Slice 011 smoke failed: menus=%d assignments=%d field=%d handles=%d effector=%d numeric=%d "
        "scroll=%d cloner=%d effect=%d createAssign=%d\n",
        menus, assignments, field_page, all_field_handles, effector_page, numeric_route,
        scroll_preserved, cloner_page, effected, create_assign_selected);
    return passed;
  }
