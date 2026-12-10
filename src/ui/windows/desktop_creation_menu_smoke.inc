  // Exercise the real canvas popup: shared catalogs, nested menu search and command undo.
  {
    const auto check_menu = [&](bool ok, const char* label) {
      if (!ok) { passed = false; std::fprintf(stderr, "Canvas creation menu: %s\n", label); }
    };
    const auto catalog = [](auto&& self, QMenu* menu, const QString& prefix,
                            int& search_fields) -> QStringList {
      QStringList result;
      for (auto* action : menu->actions()) {
        if (qobject_cast<QWidgetAction*>(action)) { ++search_fields; continue; }
        if (action->isSeparator()) continue;
        const auto path = prefix + action->text();
        if (auto* child = action->menu())
          result.append(self(self, child, path + QLatin1Char('/'), search_fields));
        else result.append(path);
      }
      return result;
    };
    {
      // A triggered command leads the next search, ahead of the menu's own order.
      QMenu usage_menu;
      auto* unused = usage_menu.addAction(QStringLiteral("Usage Order Unused"));
      unused->setObjectName(QStringLiteral("UsageOrderSmokeUnused"));
      auto* used = usage_menu.addAction(QStringLiteral("Usage Order Used"));
      used->setObjectName(QStringLiteral("UsageOrderSmokeUsed"));
      add_menu_search(usage_menu, QStringLiteral("usageOrderSearch"), {}, {});
      Q_EMIT usage_menu.aboutToShow();
      used->trigger();
      usage_menu.findChild<QLineEdit*>(QStringLiteral("usageOrderSearch"))
          ->setText(QStringLiteral("usage order"));
      check_menu(usage_menu.actions().value(1) == used, "search lists the most used command first");
    }
    auto* create = findChild<QMenu*>(QStringLiteral("CreateMenu"));
    check_menu(create != nullptr, "canonical Create menu exists");
    const auto check_availability = [&](bool hierarchy, bool fx) {
      for (const auto index : {1, 2, 5}) {
        const bool enabled = index == 5 || hierarchy;
        auto* category = creation_bar_->categories()[index];
        check_menu(category->isEnabled() == enabled && category->popupMenu()->menuAction()->isEnabled() == enabled,
                   "toolbar creation eligibility");
        if (create) for (auto* action : create->actions())
          if (action->text() == category->text())
            check_menu(action->isEnabled() == enabled, "Create menu shares eligibility");
      }
      check_menu(creation_actions_->create_filter_layer_action()->isEnabled(), "FX layer stays enabled");
      for (const auto& prefix : {QStringLiteral("Toolbar"), QString{}})
        for (const auto& name : {QStringLiteral("AddFxGroup"), QStringLiteral("AddGaussianBlur")}) {
          auto* action = findChild<QAction*>(prefix + name);
          check_menu(action && action->isEnabled() == fx, "FX filters and group require an eligible selection");
        }
    };
    if (create) {
      for (auto* category : creation_bar_->categories()) {
        QMenu* submenu = nullptr;
        for (auto* action : create->actions())
          if (action->text() == category->text()) submenu = action->menu();
        check_menu(submenu != nullptr, "toolbar category exists in Create");
        if (!submenu) continue;
        int toolbar_searches = 0, context_searches = 0;
        check_menu(catalog(catalog, category->popupMenu(), {}, toolbar_searches) ==
                       catalog(catalog, submenu, {}, context_searches), "matching creation catalogs");
        check_menu(toolbar_searches == 1 && context_searches == 0,
                   "toolbar keeps search; Create submenus have none");
      }
    }
    const auto original_selection = editor_.session.selection();
    const auto original_effect = editor_.session.selected_effect();
    if (editor_.fields.create_field(vecto::core::FieldKind::linear, vecto::core::CreationMode::normal).ok) {
      sync_panels(); check_availability(false, false);
      check_menu(editor_.session.undo().ok, "invalid-selection fixture undoes");
    } else check_menu(false, "create invalid-selection fixture");
    (void)editor_.session.set_selection({}, std::nullopt, false);
    sync_panels(); check_availability(true, false);
    const auto menu_document = editor_.session.document();
    const auto menu_history = editor_.session.undo_size();
    bool inspected = false;
    canvas_->activate_move_tool();
    QTimer::singleShot(0, this, [&] {
      auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      check_menu(popup != nullptr, "right click opens a menu");
      if (!popup) return;
      inspected = true;
      auto* search = popup->findChild<QLineEdit*>(QStringLiteral("canvasContextMenuSearch"));
      const auto original = popup->actions();
      auto* search_action = qobject_cast<QWidgetAction*>(original.value(0));
      check_menu(search && search_action && search_action->defaultWidget() == search,
                 "search is the first row");
      check_menu(create && original.value(1) == create->menuAction(), "shared Create submenu");
      if (!search || !create) { popup->close(); return; }
      search->setText(QStringLiteral("cloner"));
      check_menu(std::ranges::any_of(popup->actions(), [](auto* action) {
        return action->text() == QStringLiteral("Cloner") && action->isEnabled();
      }), "search allows generator creation without a selection");
      search->setText(QStringLiteral("create"));
      check_menu(!popup->actions().contains(creation_actions_->create_rectangle_action()),
                 "search ignores submenu names");
      const auto* clear = search->findChild<QToolButton*>();
      check_menu(clear && std::abs(clear->geometry().center().y() - search->rect().center().y()) <= 1,
                 "clear button is vertically centered");
      search->setText(QStringLiteral("gaussian blur"));
      check_menu(popup->actions().size() == 2 && !popup->actions().back()->isEnabled(),
                   "search cannot bypass disabled FX");
      search->setText(QStringLiteral("fx layer"));
      check_menu(popup->actions().size() == 4 &&
                     popup->actions().value(1) == creation_actions_->create_filter_layer_action() &&
                     popup->actions().value(1)->isEnabled(), "search allows FX layers without a selection");
      check_menu(popup->actions().back()->text() == QStringLiteral("1 result") &&
                     !popup->actions().back()->isEnabled(), "the last row counts one result");
      search->setText(QStringLiteral("darker"));
      check_menu(std::ranges::any_of(popup->actions(), [](auto* action) {
        return action->text() == QStringLiteral("Darker");
      }), "search includes ordinary context commands");
      search->setText(QStringLiteral("no-such-canvas-command"));
      check_menu(popup->actions().size() == 2 && !popup->actions().back()->isEnabled(),
                 "no-match result");
      search->clear();
      check_menu(popup->actions() == original, "clearing restores hierarchy");
      search->setText(QStringLiteral("e"));
      check_menu(popup->actions().size() == 23 &&
                     popup->actions().back()->text().startsWith(QStringLiteral("20 of ")),
                 "search shows at most 20 results and counts all of them");
      check_menu(popup->size() == popup->sizeHint() && popup->maximumHeight() == QWIDGETSIZE_MAX,
                 "search releases the popup's size and fits its rows");
      search->setText(QStringLiteral("rectangle"));
      check_menu(popup->actions().value(1) == creation_actions_->create_rectangle_action() &&
                     creation_actions_->create_rectangle_action()->isVisible(), "search reuses the canonical command");
      int search_fields = 0;
      check_menu(catalog(catalog, creation_bar_->categories()[0]->popupMenu(), {}, search_fields)
                     .contains(QStringLiteral("Primitives/Rectangle")), "toolbar stays unfiltered");
      QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
      QApplication::sendEvent(search, &enter);
      popup->close();
    });
    // The selection's pivot handle can sit at the canvas centre and owns its own
    // keyframe menu, so open the canvas menu on empty space near the corner.
    const QPointF menu_point{12.0, 12.0};
    QMouseEvent right_click(QEvent::MouseButtonPress, menu_point,
        canvas_->mapToGlobal(menu_point.toPoint()), Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &right_click);
    QApplication::processEvents();
    check_menu(inspected, "canvas popup inspected");
    check_menu(editor_.session.undo_size() == menu_history + 1 && editor_.session.selection().primary &&
                   editor_.session.document().find_primitive(*editor_.session.selection().primary),
               "Enter creates a rectangle");
    check_availability(true, true);
    if (editor_.session.undo_size() == menu_history + 1)
      check_menu(editor_.session.undo().ok && editor_.session.document() == menu_document, "creation undoes cleanly");
    (void)editor_.session.set_selection(original_selection.ordered, original_selection.primary, false);
    if (original_effect) (void)editor_.session.select_effect(original_effect);
    canvas_->submit_scene(); sync_panels();
  }
