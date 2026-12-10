  bool run_object_manager_tags_smoke() {
    using namespace vecto::core;
    const auto fail = [](const char* message) {
      std::fprintf(stderr, "Object Manager tag smoke failed: %s\n", message);
      return false;
    };
    (void)editor_.session.set_selection(std::nullopt);
    if (!editor_.creation.create_rectangle().ok) return fail("create rectangle");
    const auto owner = *editor_.session.selection().primary;
    sync_panels();
    object_manager_->opacity()->setFocus(Qt::OtherFocusReason);
    QApplication::processEvents();
    const auto opacity_before = editor_.session.document();
    const auto opacity_undo = editor_.session.undo_size();
    const auto wheel_opacity = [&] {
      const QPointF point = object_manager_->opacity()->rect().center();
      QWheelEvent event(point, object_manager_->opacity()->mapToGlobal(point.toPoint()), {}, QPoint(0, -120),
                        Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
      QApplication::sendEvent(object_manager_->opacity(), &event);
    };
    for (const bool wheel : {true, false}) {
      if (wheel) wheel_opacity();
      else for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent event(type, Qt::Key_Down, Qt::NoModifier);
        QApplication::sendEvent(object_manager_->opacity(), &event);
      }
      if (editor_.session.transaction_active() || editor_.session.undo_size() != opacity_undo + 1 ||
          std::abs(editor_.session.document().object_of(owner)->opacity - .99) > 1e-9)
        return fail("opacity wheel/arrow commits exactly once before focus leaves the field");
      if (!editor_.session.undo().ok || editor_.session.document() != opacity_before || !editor_.session.redo().ok ||
          std::abs(editor_.session.document().object_of(owner)->opacity - .99) > 1e-9 || !editor_.session.undo().ok)
        return fail("opacity wheel/arrow undo and redo");
      sync_panels();
    }
    if (!editor_.session.begin_transaction("Unrelated opacity smoke gesture").ok)
      return fail("begin unrelated gesture");
    wheel_opacity();
    if (!editor_.session.transaction_active() || editor_.session.document() != opacity_before)
      return fail("opacity step leaves another owner's transaction intact");
    if (!editor_.session.cancel_transaction().ok) return fail("cancel unrelated gesture");
    sync_panels();
    if (!editor_.effects.add_effect(owner, EffectType::gaussian_blur).ok) return fail("add initial effect");
    const auto definition = editor_.session.selected_effect()->definition;
#ifdef VECTO_HAS_PHYSICS
    if (!editor_.physics.add_rigid_bodies().ok) return fail("attach physics");
#endif
    sync_panels();
    const auto row_for = [&](const Uuid& id) -> QModelIndex {
      return object_manager_->tree()->rowIndex(QString::fromStdString(id.text()));
    };
    const auto* rows = object_manager_->tree()->model();
    const auto click = [&](QPoint point) {
      for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, point, object_manager_->tree()->viewport()->mapToGlobal(point), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QApplication::sendEvent(object_manager_->tree()->viewport(), &event);
      }
    };
    auto row = row_for(owner);
    if (!row.isValid() || rows->rowCount(row) != 2) return fail("flat effect rows");
    object_manager_->tree()->setExpanded(row, false);
    object_manager_->tree()->scrollTo(row);
    const bool physics = row.data(kHierarchyHasPhysicsRole).toBool();
    click(hierarchy_tag_rect(object_manager_->tree()->visualRect(row), false, physics).center());
    if (!object_manager_->tree()->isExpanded(row)) return fail("FX badge expansion");
    if (row.data(kHierarchyFocusedTagRole).toInt() != static_cast<int>(HierarchyTagFocus::fx))
      return fail("FX focus highlight");
    click(hierarchy_tag_rect(object_manager_->tree()->visualRect(row), false, physics).center());
    if (!object_manager_->tree()->isRowHidden(0, row) || !object_manager_->tree()->isRowHidden(1, row)) return fail("FX hides rows");
    sync_panels(); row = row_for(owner);
    if (!object_manager_->tree()->isRowHidden(0, row)) return fail("collapsed FX persists through refresh");
    click(hierarchy_tag_rect(object_manager_->tree()->visualRect(row), false, physics).center());
    if (object_manager_->tree()->isRowHidden(0, row) || object_manager_->tree()->isRowHidden(1, row)) return fail("FX shows rows again");
    const auto add_row = rows->index(1, 0, row);
    object_manager_->tree()->scrollTo(add_row);
    click(object_manager_->tree()->visualRect(add_row).center());
    auto* menu = object_manager_->tree()->findChild<QMenu*>(QStringLiteral("ObjectManagerAddEffectMenu"));
    if (!menu || !menu->isVisible()) return fail("inline catalog opens");
    menu->setAttribute(Qt::WA_DeleteOnClose, false);  // Reopen this fixture through the hover checks.
    auto* appearance_fx = attributes_panel_->appearance_attributes()->findChild<QToolButton*>(QStringLiteral("AppearanceAddFx"));
    auto* toolbar_fx = findChild<QMenu*>(QStringLiteral("ToolbarFxMenu"));
    auto* create_fx = findChild<QMenu*>(QStringLiteral("CreateFxMenu"));
    const std::function<QStringList(QMenu*)> catalog = [&](QMenu* source) {
      QStringList result;
      auto actions = source->actions();
      // Toolbar/Create also offer object creation after the shared FX catalog.
      if (actions.size() >= 2 && actions.back() == creation_actions_->create_filter_layer_action() &&
          actions.at(actions.size() - 2)->isSeparator()) {
        actions.removeLast(); actions.removeLast();
      }
      for (auto* action : actions) {
        // The toolbar's creation menus lead with their search field; it is not an FX entry.
        if (qobject_cast<QWidgetAction*>(action)) continue;
        if (action->menu()) {
          result.push_back(QStringLiteral("menu:") + action->text());
          result.append(catalog(action->menu()));
          result.push_back(QStringLiteral("end-menu"));
        } else if (action->isSeparator()) {
          result.push_back(QStringLiteral("separator"));
        } else {
          result.push_back(QStringLiteral("effect:%1:%2")
              .arg(action->data().toInt()).arg(action->text()));
        }
      }
      return result;
    };
    const auto shared_catalog = catalog(menu);
    // Name the first entry where a surface diverges, so a failure is diagnosable.
    const auto report_divergence = [&](const char* surface, const QStringList& other) {
      if (other == shared_catalog) return;
      qsizetype index = 0;
      while (index < shared_catalog.size() && index < other.size() &&
             shared_catalog.at(index) == other.at(index)) {
        ++index;
      }
      const auto expected = index < shared_catalog.size() ? shared_catalog.at(index) : QStringLiteral("<end>");
      const auto actual = index < other.size() ? other.at(index) : QStringLiteral("<end>");
      std::fprintf(stderr, "%s FX menu diverges at entry %lld: Object Manager '%s' vs '%s'\n", surface,
                   static_cast<long long>(index), expected.toUtf8().constData(), actual.toUtf8().constData());
    };
    if (appearance_fx && appearance_fx->menu()) report_divergence("Appearance", catalog(appearance_fx->menu()));
    if (toolbar_fx) report_divergence("Toolbar", catalog(toolbar_fx));
    if (create_fx) report_divergence("Create", catalog(create_fx));
    if (!appearance_fx || !appearance_fx->menu() || !toolbar_fx || !create_fx ||
        shared_catalog != catalog(appearance_fx->menu()) ||
        shared_catalog != catalog(toolbar_fx) || shared_catalog != catalog(create_fx))
      return fail("all FX add surfaces share entries, effect types, categories and separators");
    // FX Group leads the structural entries (FX Graph, FX Reference, FX Baker); a separator
    // divides them from the first category.
    const auto top = menu->actions();
    const auto first_separator = std::find_if(top.begin(), top.end(), [](QAction* a) { return a->isSeparator(); });
    const auto first_category = std::find_if(top.begin(), top.end(), [](QAction* a) { return a->menu() != nullptr; });
    if (top.size() < 2 || top.front()->data().toInt() != static_cast<int>(EffectType::group) ||
        first_separator == top.end() || first_separator > first_category ||
        std::any_of(top.begin(), first_separator, [](QAction* a) { return !a->data().isValid(); }))
      return fail("FX Group first with separator beneath");
    std::array<int, static_cast<std::size_t>(EffectType::unknown)> type_counts{};
    for (auto* action : menu->findChildren<QAction*>()) {
      if (!action->data().isValid()) continue;
      const auto type = action->data().toUInt();
      if (type >= type_counts.size()) return fail("unknown effect in shared catalog");
      ++type_counts[type];
    }
    // Masks come from Add Mask and Repeat steps from their own rows; graph-only members exist
    // only as FX Graph or object graph nodes. Every other kind is in the catalog exactly once.
    const auto catalog_kind = [](std::size_t type) {
      const auto kind = static_cast<EffectType>(type);
      return kind != EffectType::mask && kind != EffectType::step && !fx_graph_only_effect(kind) &&
          !object_graph_only_effect(kind);
    };
    bool catalog_complete = true;
    for (std::size_t type = 0; type < type_counts.size(); ++type) {
      if (type_counts[type] != (catalog_kind(type) ? 1 : 0)) {
        std::fprintf(stderr, "EffectType %zu appears %d times in the shared catalog\n", type, type_counts[type]);
        catalog_complete = false;
      }
    }
    if (!catalog_complete)
      return fail("every registered EffectType must appear exactly once in the shared catalog");
    const auto intent_before_hover = editor_.session.document();
    const auto selected_before_hover = editor_.session.selected_effect();
    const auto undo_before_hover = editor_.session.undo_size();
    const auto geometry_before_hover = editor_.frame.metrics().source_path_evaluations;
    const auto has_preview = [&](EffectType type) {
      for (const auto& item : editor_.frame.scene().items) if (item.owner == owner)
        for (const auto& style : item.style_program)
          for (const auto& effect : style.effects) if (effect.type == type) return true;
      return false;
    };
    for (auto* surface : {menu, appearance_fx->menu(), toolbar_fx, create_fx}) {
      surface->popup(object_manager_->tree()->viewport()->mapToGlobal(QPoint(20, 20)));
      for (auto type : {EffectType::directional_blur, EffectType::film_grain}) {
        QAction* action{};
        for (auto* candidate : surface->findChildren<QAction*>())
          if (candidate->data().isValid() && candidate->data().toInt() == static_cast<int>(type)) action = candidate;
        if (!action) return fail("hover preview action exists");
        action->hover(); QApplication::processEvents();
        if (!editor_.effects.effect_compare_token() || !has_preview(type) ||
            editor_.session.document() != intent_before_hover || editor_.session.selected_effect() != selected_before_hover ||
            editor_.session.undo_size() != undo_before_hover) return fail("all Add FX menus preview without authoring or selecting");
      }
      surface->close(); QApplication::processEvents();
      if (editor_.effects.effect_compare_token() || has_preview(EffectType::film_grain) || has_preview(EffectType::directional_blur))
        return fail("closing any Add FX menu restores the source scene");
    }
    if (editor_.frame.metrics().source_path_evaluations != geometry_before_hover)
      return fail("FX hover previews reuse source geometry");
    if (!editor_.session.set_selection(std::nullopt).ok) return fail("clear owner before inline FX addition");
    sync_panels();
    attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());
    const auto undo_before = editor_.session.undo_size();
    auto* directional = menu->findChild<QAction*>(QStringLiteral("AppearanceAddDirectionalBlur"));
    if (!directional) return fail("blur catalog contents");
    menu->popup(object_manager_->tree()->mapToGlobal(QPoint(20, 20)));
    directional->hover();
    QApplication::processEvents();
    if (!editor_.effects.effect_compare_token()) return fail("inline FX preview before apply");
    directional->trigger();
    menu->close();
    QApplication::processEvents();
    delete menu;
    const auto* effects = editor_.session.document().effects.effect_entries(definition);
    if (!effects || effects->size() != 2 ||
        effects->back().type != EffectType::directional_blur ||
        editor_.session.selection().primary != owner || editor_.effects.effect_compare_token() ||
        editor_.session.selected_effect() != std::optional{EffectSelection{definition, effects->back().id}} ||
        editor_.session.undo_size() != undo_before + 1 ||
        editor_.session.document().appearance.appearance_of(owner)->style_tags.size() != 1 ||
        attributes_panel_->tabs()->currentWidget() != attributes_panel_->appearance_attributes()) return fail("exact Style addition and Attributes");
    const std::array effect_ids{effects->front().id, effects->back().id};
    const auto only_effect_selected = [&](const Uuid& id) {
      const auto selected = object_manager_->tree()->selectionModel()->selectedRows();
      return selected.size() == 1 && selected.front() == row_for(id) &&
          attributes_panel_->tabs()->currentWidget() == attributes_panel_->appearance_attributes();
    };
    if (!only_effect_selected(effect_ids.back())) return fail("new FX is the sole selected hierarchy row and inspected");
    {
      const auto before = editor_.session.document();
      auto* distance = attributes_panel_->appearance_attributes()->findChild<QDoubleSpinBox*>(QStringLiteral("EffectDirectionalDistanceField"));
      if (!distance || !distance->isEnabled() || !distance->isVisible()) return fail("new FX parameter is editable immediately");
      distance->setValue(73.0);
      QMetaObject::invokeMethod(distance, "editingFinished", Qt::DirectConnection);
      QApplication::processEvents();
      effects = editor_.session.document().effects.effect_entries(definition);
      bool evaluated = false;
      for (const auto& item : editor_.frame.scene().items) if (item.owner == owner)
        for (const auto& style : item.style_program)
          for (const auto& effect : style.effects)
            evaluated |= effect.type == EffectType::directional_blur && effect.directional_distance == 73.0;
      if (!effects || effects->back().id != effect_ids.back() || effects->back().directional_distance != 73.0 ||
          !evaluated || editor_.session.undo_size() != undo_before + 2)
        return fail("first attribute edit targets and evaluates the committed FX without reselecting");
      if (!editor_.session.undo().ok || editor_.session.document() != before || editor_.session.undo_size() != undo_before + 1)
        return fail("first FX parameter edit is one undo step");
      sync_panels();
    }
    for (const auto surface : {0, 1, 2}) {
      const bool select_badge = surface == 1;
      if (select_badge) {
        row = row_for(owner);
        object_manager_->tree()->scrollTo(row);
        click(hierarchy_tag_rect(object_manager_->tree()->visualRect(row), false, physics).center());
        QApplication::processEvents();
        if (editor_.session.selected_effect()) return fail("FX badge selected without a filter row");
      }
      const auto before = editor_.session.document();
      auto* surface_menu = surface == 2 ? create_fx : toolbar_fx;
      auto* projected = surface_menu->findChild<QAction*>(surface == 2 ? QStringLiteral("AddProjectedShadow")
                                                                      : QStringLiteral("ToolbarAddProjectedShadow"));
      if (!projected) return fail("Projected Shadow available in FX creation menu");
      surface_menu->popup(object_manager_->tree()->mapToGlobal(QPoint(20, 20)));
      projected->hover();
      QApplication::processEvents();
      if (!editor_.effects.effect_compare_token() || editor_.session.document() != before ||
          editor_.session.displayed_document().appearance.appearance_of(owner)->style_tags.size() != 1)
        return fail("toolbar FX preview appends to selected stack without creating a Style");
      projected->trigger();
      surface_menu->close();
      QApplication::processEvents();
      effects = editor_.session.document().effects.effect_entries(definition);
      if (!effects || effects->size() != 3 || effects->back().type != EffectType::projected_shadow ||
          editor_.session.document().appearance.appearance_of(owner)->style_tags.size() != 1 ||
          editor_.session.undo_size() != undo_before + 2) return fail("creation menu adds Projected Shadow to exact Style");
      if (!only_effect_selected(effects->back().id)) return fail("FX creation selects and inspects only the new effect");
      if (!editor_.session.undo().ok || editor_.session.document() != before || editor_.session.undo_size() != undo_before + 1)
        return fail("toolbar FX addition has single-step undo");
      sync_panels();
    }
    // Selection changes below record selection-only history steps ("Select Objects").
    const auto undo_after_surfaces = editor_.session.undo_size();
    for (const auto& id : effect_ids) {
      if (!editor_.session.set_selection(std::nullopt).ok) return fail("clear source selection before FX click");
      sync_panels();
      auto effect_row = row_for(id);
      object_manager_->tree()->scrollTo(effect_row);
      click(object_manager_->tree()->visualRect(effect_row).center());
      if (!editor_.session.selected_effect() || editor_.session.selected_effect()->effect != id ||
          attributes_panel_->tabs()->currentWidget() != attributes_panel_->appearance_attributes())
        return fail("single-click effect parameter selection");
    }
    {
      auto first = row_for(effect_ids.front());
      object_manager_->tree()->scrollTo(first);
      const auto point = object_manager_->tree()->visualRect(first).center();
      for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, point, object_manager_->tree()->viewport()->mapToGlobal(point), Qt::LeftButton,
            type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::ControlModifier);
        QApplication::sendEvent(object_manager_->tree()->viewport(), &event);
      }
      QApplication::processEvents();
      if (!object_manager_->tree()->selectionModel()->isSelected(row_for(effect_ids.front())) || !object_manager_->tree()->selectionModel()->isSelected(row_for(effect_ids.back())))
        return fail("Ctrl-click FX multi-selection");
      sync_panels();
      if (!object_manager_->tree()->selectionModel()->isSelected(row_for(effect_ids.front())) || !object_manager_->tree()->selectionModel()->isSelected(row_for(effect_ids.back())))
        return fail("FX multi-selection survives refresh");
      if (!editor_.effects.add_effect(definition, EffectType::group).ok) return fail("create FX group");
      const auto group = editor_.session.selected_effect()->effect;
      sync_panels();
      auto group_row = row_for(group);
      if (!group_row.isValid() || rows->rowCount(group_row) != 1) return fail("FX group has explicit add row");
      show_manager_effect_menu(rows->index(0, 0, group_row));
      auto* group_menu = object_manager_->tree()->findChild<QMenu*>(QStringLiteral("ObjectManagerAddEffectMenu"));
      auto* action = group_menu ? group_menu->findChild<QAction*>(QStringLiteral("AppearanceAddFxGroup")) : nullptr;
      if (!action || catalog(group_menu) != shared_catalog) return fail("group uses shared FX menu");
      action->trigger(); group_menu->close(); QApplication::processEvents();
      const auto nested = editor_.session.selected_effect()->effect;
      if (!row_for(nested).isValid() || row_for(nested).parent() != row_for(group)) return fail("Object Manager adds nested groups");
      show_manager_effect_menu(rows->index(0, 0, row_for(nested)));
      group_menu = object_manager_->tree()->findChild<QMenu*>(QStringLiteral("ObjectManagerAddEffectMenu"));
      action = group_menu ? group_menu->findChild<QAction*>(QStringLiteral("AppearanceAddGaussianBlur")) : nullptr;
      if (!action || catalog(group_menu) != shared_catalog) return fail("nested group uses shared FX menu");
      action->trigger(); group_menu->close(); QApplication::processEvents();
      const auto added = editor_.session.selected_effect()->effect;
      if (!row_for(added).isValid() || row_for(added).parent() != row_for(nested)) return fail("Object Manager adds FX inside nested group");
      if (!editor_.session.undo().ok || !editor_.session.undo().ok || !editor_.session.undo().ok) return fail("nested group add undo");
    }
    while (editor_.session.undo_size() > undo_after_surfaces) {
      if (!editor_.session.undo().ok) return fail("undo selection steps");
    }
    if (!editor_.session.undo().ok || editor_.session.document().effects.effect_entries(definition)->size() != 1)
      return fail("single-step undo");
    {
      const auto before = editor_.session.document();
      if (!editor_.effects.add_effect(definition, EffectType::group).ok) return fail("first selection group");
      const auto first_group = editor_.session.selected_effect()->effect;
      if (!editor_.effects.add_effect(definition, EffectType::group).ok) return fail("second selection group");
      const auto second_group = editor_.session.selected_effect()->effect;
      if (!editor_.effects.set_effect_properties({{definition, second_group}},
          {.group_composition = EffectGroupComposition::replace}).ok) return fail("distinct group composition");
      sync_panels();
      auto* composition = attributes_panel_->appearance_attributes()->findChild<QComboBox*>(QStringLiteral("EffectGroupComposition"));
      for (const auto& id : {first_group, second_group}) {
        auto group_row = row_for(id);
        object_manager_->tree()->scrollTo(group_row);
        click(object_manager_->tree()->visualRect(group_row).center());
        if (!composition || !composition->isVisible() || composition->currentIndex() != (id == first_group ? 0 : 1))
          return fail("single FX group click must not retain stale mixed composition");
      }
      auto first = row_for(first_group);
      object_manager_->tree()->scrollTo(first);
      const auto point = object_manager_->tree()->visualRect(first).center();
      for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, point, object_manager_->tree()->viewport()->mapToGlobal(point), Qt::LeftButton,
            type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::ControlModifier);
        QApplication::sendEvent(object_manager_->tree()->viewport(), &event);
      }
      QApplication::processEvents();
      if (composition->currentIndex() != -1) return fail("actual FX group multi-selection shows mixed composition");
      // Plain-click the already-current group to replace, not retain, the multi-selection.
      click(object_manager_->tree()->visualRect(row_for(first_group)).center());
      if (composition->currentIndex() != 0) return fail("plain click clears the previous FX multi-selection");
      if (!editor_.session.undo().ok || !editor_.session.undo().ok || !editor_.session.undo().ok || editor_.session.document() != before)
        return fail("selection regression fixture undo");
    }
    sync_panels();
#ifdef VECTO_HAS_PHYSICS
    row = row_for(owner);
    object_manager_->tree()->scrollTo(row);
    bool routed{};
    const auto physics_action = object_manager_->tree()->physicsTagActivated;
    object_manager_->tree()->physicsTagActivated = [&](Uuid id) { routed = true; physics_action(id); };
    click(hierarchy_tag_rect(object_manager_->tree()->visualRect(row), true, true).center());
    object_manager_->tree()->physicsTagActivated = physics_action;
    if (row_for(owner).data(kHierarchyFocusedTagRole).toInt() != static_cast<int>(HierarchyTagFocus::physics))
      return fail("Physics focus survives Attributes refresh");
    if (!routed || attributes_panel_->tabs()->currentWidget() != attributes_panel_->physics_attributes_scroll() ||
        editor_.session.selection().primary != owner || editor_.session.selected_effect()) return fail("Physics selection and Attributes");
    if (!editor_.paths.activate_pen().ok || !editor_.paths.begin_pen_path({200,200}).ok || !editor_.paths.append_pen_anchor({400,200}).ok ||
        !editor_.paths.finish_pen_path().ok || !editor_.physics.add_ropes().ok) return fail("create tagged open Curve");
    const auto rope_owner = *editor_.session.selection().primary;
    const auto rope_document = editor_.session.document();
    sync_panels();
    row = row_for(rope_owner);
    object_manager_->tree()->scrollTo(row);
    click(hierarchy_tag_rect(object_manager_->tree()->visualRect(row), true, true).center());
    if (attributes_panel_->tabs()->currentWidget() != attributes_panel_->physics_attributes_scroll()) return fail("Rope Attributes activation");
    QKeyEvent remove_tag(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(object_manager_->tree(), &remove_tag);
    if (editor_.session.document().physics.rope(rope_owner) || !editor_.session.document().find_path(rope_owner) ||
        *editor_.session.document().find_path(rope_owner) != *rope_document.find_path(rope_owner))
      return fail("Delete key removes Rope without deleting or editing Curve");
    if (attributes_panel_->tabs()->indexOf(attributes_panel_->physics_attributes_scroll()) >= 0 ||
        attributes_panel_->tabs()->currentWidget() == attributes_panel_->physics_attributes_scroll()) return fail("removed Rope settings tab disappears");
    if (!editor_.session.undo().ok || editor_.session.document() != rope_document) return fail("undo Rope tag deletion");
    sync_panels();
    if (attributes_panel_->tabs()->indexOf(attributes_panel_->physics_attributes_scroll()) < 0) return fail("undo restores Physics tab");
    row = row_for(rope_owner);
    object_manager_->tree()->scrollTo(row);
    click(hierarchy_tag_rect(object_manager_->tree()->visualRect(row), true, true).center());
    delete_selected_objects();
    if (editor_.session.document().physics.rope(rope_owner) || !editor_.session.document().find_path(rope_owner) ||
        attributes_panel_->tabs()->indexOf(attributes_panel_->physics_attributes_scroll()) >= 0) return fail("Delete command removes tag and settings");
#endif
    std::fprintf(stdout, "Object Manager tag smoke passed: single-click FX, inline Add Effect, exact Style undo, Physics Attributes\n");
    return true;
  }
