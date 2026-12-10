  void run_dock_header_smoke(const QString& output) {
    QDir().mkpath(output);
    QStringList failures;
    // Every failure is printed with its name and the measured values, so a run
    // pinpoints the stale expectation or the regression without a debugger.
    const auto check = [&](bool ok, const char* message, const QString& detail = {}) {
      if (!ok) {
        const auto line = detail.isEmpty() ? QString::fromUtf8(message)
                                           : QString::fromUtf8(message) + QStringLiteral(" (") + detail + u')';
        failures.push_back(line);
        std::fprintf(stderr, "dock header: FAIL %s\n", qPrintable(line));
      }
      return ok;
    };
    const auto rect_text = [](const QRect& rect) {
      return QStringLiteral("%1,%2 %3x%4").arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height());
    };
    // WorkspaceDocks retabs on a zero-length timer after a collapse or expand;
    // let it run (and relayout) before measuring.
    const auto settle = [] {
      QCoreApplication::processEvents();
      QCoreApplication::processEvents();
    };
    const auto original_workspace = workspace_;
    const auto original_panels = workspace_docks_->savePanels();
    check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok, "selected rectangle fixture");
    const auto original_document = editor_.session.document();
    const auto original_selection = editor_.session.selection();
    const auto original_history = editor_.session.undo_size();
    workspace_ = vecto::application::default_workspace();
    workspace_docks_->resetPanels();
    resize(1920, 1080);
    sync_panels();
    settle();
    raise();
    activateWindow();
    const auto native = reinterpret_cast<HWND>(winId());
    SetForegroundWindow(native);
    settle_compositor_for_capture();
    check(GetForegroundWindow() == native, "native window foreground");
    const auto capture = [&](const char* name) {
      settle_compositor_for_capture();
      check(externally_composed_native_widget(*this).save(
          output + u'/' + QString::fromUtf8(name) + QStringLiteral(".png")), "native capture");
    };
    const auto verify = [&](bool collapsed) {
      auto* dock = dock_chrome_->right_dock();
      auto* toggle = dock_chrome_->collapse_button();
      const auto state = QString::fromUtf8(collapsed ? "collapsed" : "expanded");
      const auto right_bounds = workspace_docks_->rightPanelBounds();
      // DockChrome::place_right_dock(): collapsed, the dock is the 40 px rail and
      // always shows. Expanded, it is a 40x34 header overlay that only shows
      // while the native tab strip leaves the top-right 44 px free; otherwise the
      // View menu's Toggle Right Dock is the expanded collapse control.
      const bool header_room = workspace_docks_->rightHeaderHasSpace(44);
      const bool dock_expected = collapsed || (!right_bounds.isEmpty() && header_room);
      const auto placement = QStringLiteral("%1: parent is dock %2, visible %3, dock visible %4, header room %5, "
                                            "dock %6, toggle %7")
                                 .arg(state)
                                 .arg(static_cast<int>(toggle->parentWidget() == dock))
                                 .arg(static_cast<int>(toggle->isVisible()))
                                 .arg(static_cast<int>(dock->isVisible()))
                                 .arg(static_cast<int>(header_room))
                                 .arg(rect_text(dock->geometry()), rect_text(toggle->geometry()));
      check(dock->isVisible() == dock_expected, "dock shows when collapsed or when the tab strip leaves room",
            placement);
      if (dock->isVisible()) {
        check(toggle->parentWidget() == dock && toggle->isVisible() &&
                  dock->rect().contains(toggle->geometry()) && toggle->y() == 2,
              "toggle sits at the top of the shown dock", placement);
        // The right dock is a borderless rounded surface (#rightDock in ui_theme.cpp),
        // so its top row must match the bare surface. Sample that surface away from
        // the toggle: below it on the tall rail, in the gap above it on the 34 px
        // header overlay. The grab is in physical pixels (DPR 1.5 on Windows).
        const auto dock_pixels = dock->grab().toImage();
        const qreal scale = dock_pixels.devicePixelRatio();
        const auto toggle_rect = toggle->geometry();
        const int below_toggle = dock->height() - (toggle_rect.bottom() + 1);
        const qreal surface_y = below_toggle >= 8 ? toggle_rect.bottom() + 1 + below_toggle / 2.0
                                                  : toggle_rect.top() / 2.0;
        const int sample_x = dock_pixels.width() / 2;
        const int surface_row = std::clamp(static_cast<int>(surface_y * scale), 1, dock_pixels.height() - 1);
        const auto top_color = dock_pixels.pixelColor(sample_x, 0);
        const auto surface_color = dock_pixels.pixelColor(sample_x, surface_row);
        check(top_color == surface_color, "dock top shows no stray line over its surface",
              QStringLiteral("%1: top %2, surface %3 at row %4, image %5x%6")
                  .arg(state, top_color.name(QColor::HexArgb), surface_color.name(QColor::HexArgb))
                  .arg(surface_row)
                  .arg(dock_pixels.width())
                  .arg(dock_pixels.height()));
      }
      const int quick_bar_y = context_->mapTo(this, QPoint{}).y();
      check(dock->y() == quick_bar_y, "dock alongside quick bar",
            QStringLiteral("%1: dock y %2, quick bar y %3").arg(state).arg(dock->y()).arg(quick_bar_y));
      check(object_manager_->isVisible() != collapsed && attributes_panel_->isVisible() != collapsed,
            "panel pages follow collapse",
            QStringLiteral("%1: objects visible %2, attributes visible %3")
                .arg(state)
                .arg(static_cast<int>(object_manager_->isVisible()))
                .arg(static_cast<int>(attributes_panel_->isVisible())));
      // The collapsed rail is 40 px wide at width() - 44, leaving the 4 px shell gutter.
      check(collapsed ? dock->width() == 40 && dock->x() == width() - 44 : !right_bounds.isEmpty(),
            "collapsed rail or expanded native docks",
            QStringLiteral("%1: dock %2, window width %3, right panel bounds %4")
                .arg(state, rect_text(dock->geometry()))
                .arg(width())
                .arg(rect_text(right_bounds)));
      if (!collapsed && toggle->isVisible()) {
        // Tab bars belong to WorkspaceDocks, not to the right dock overlay; compare
        // both in window coordinates.
        const auto* tabs = workspace_docks_->tabBarFor(QStringLiteral("objects"));
        if (!check(tabs != nullptr && tabs->count() > 0, "objects panel has a tab strip")) return;
        if (!check(isAncestorOf(tabs), "objects tab strip is inside the window")) return;
        const auto header = QRect(tabs->mapTo(this, tabs->tabRect(0).topLeft()), tabs->tabRect(0).size());
        const auto toggle_rect = QRect(toggle->mapTo(this, QPoint{}), toggle->size());
        check(header.right() < toggle_rect.left(), "active tab and toggle do not overlap",
              QStringLiteral("first tab %1, toggle %2 (window coordinates)")
                  .arg(rect_text(header), rect_text(toggle_rect)));
      }
    };
    const bool native_input = !QApplication::arguments().contains(
        QStringLiteral("--dock-header-visual-only"));
    // View > Toggle Right Dock: the collapse control while the header overlay is hidden.
    auto* menu_toggle = findChild<QAction*>(QStringLiteral("ToggleRightDockMenuAction"));
    check(menu_toggle != nullptr, "View menu has Toggle Right Dock");
    const auto toggle_from_menu = [&] {
      if (menu_toggle) menu_toggle->trigger();
      settle();
    };
    const auto click_toggle = [&] {
      auto* toggle = dock_chrome_->collapse_button();
      if (!native_input) {
        toggle->click();
        settle();
        return;
      }
      const auto local = toggle->mapTo(this, toggle->rect().center());
      POINT origin{};
      ClientToScreen(native, &origin);
      check(send_real_mouse_move({origin.x + qRound(local.x() * devicePixelRatioF()),
                                  origin.y + qRound(local.y() * devicePixelRatioF())}),
            "native toggle move");
      drain_native_input();
      const auto* hit = QApplication::widgetAt(QCursor::pos());
      const auto hit_name = hit ? QString::fromUtf8(hit->metaObject()->className()) + u'#' + hit->objectName()
                                : QStringLiteral("no widget");
      if (check(hit == toggle, "toggle pointer target unobscured", QStringLiteral("cursor hit %1").arg(hit_name))) {
        check(send_real_mouse_button(true), "native toggle press");
        drain_native_input();
        check(send_real_mouse_button(false), "native toggle release");
        drain_native_input();
      }
      settle();
    };
    verify(false);
    capture("expanded-1920x1080");
    // Collapse with the header toggle when it shows, otherwise through the View menu.
    if (dock_chrome_->collapse_button()->isVisible()) {
      click_toggle();
      check(workspace_.right_dock_collapsed, "expanded header toggle collapses panel");
    } else {
      toggle_from_menu();
      check(workspace_.right_dock_collapsed, "View menu collapses panel while the header toggle is hidden");
    }
    verify(true);
    capture("collapsed-1920x1080");
    // The collapsed rail always carries the toggle: the pointer expands the panel.
    click_toggle();
    check(!workspace_.right_dock_collapsed, "collapsed rail toggle expands panel");
    verify(false);
    // Collapse again, then expand with the keyboard from the rail toggle.
    toggle_from_menu();
    check(workspace_.right_dock_collapsed, "View menu collapses panel");
    verify(true);
    if (native_input) {
      dock_chrome_->collapse_button()->setFocus(Qt::TabFocusReason);
      check(dock_chrome_->collapse_button()->hasFocus(), "collapsed toggle remains keyboard focusable");
      INPUT keys[2]{};
      keys[0].type = keys[1].type = INPUT_KEYBOARD;
      keys[0].ki.wVk = keys[1].ki.wVk = VK_SPACE;
      keys[1].ki.dwFlags = KEYEVENTF_KEYUP;
      check(SendInput(2, keys, sizeof(INPUT)) == 2, "native keyboard activation");
      drain_native_input();
      settle();
    } else {
      dock_chrome_->collapse_button()->click();
      settle();
    }
    check(!workspace_.right_dock_collapsed, "keyboard toggle expands panel");
    verify(false);
    QElapsedTimer timer;
    timer.start();
    for (int iteration = 0; iteration < 200; ++iteration) {
      workspace_docks_->resizeDocks({workspace_docks_->panel(QStringLiteral("objects"))},
                                    {460 + iteration % 301}, Qt::Horizontal);
      apply_layout();
    }
    const auto mean_ms = timer.nsecsElapsed() / 1e6 / 200.0;
    check(mean_ms < 16.7, "mean layout cost under one frame",
          QStringLiteral("mean %1 ms").arg(mean_ms, 0, 'f', 3));
    workspace_docks_->resizeDocks({workspace_docks_->panel(QStringLiteral("objects"))},
                                  {760}, Qt::Horizontal);
    apply_layout();
    settle();
    verify(false);
    capture("wide-dock");
    // Too narrow for the panels: the layout forces the collapsed rail.
    resize(1200, 820);
    apply_layout();
    settle();
    verify(true);
    capture("narrow-1200x820");
    resize(1920, 1080);
    apply_layout();
    settle();
    verify(false);
    check(editor_.session.document() == original_document && editor_.session.undo_size() == original_history &&
          editor_.session.selection().ordered == original_selection.ordered &&
          editor_.session.selection().primary == original_selection.primary,
          "layout leaves document selection and history unchanged");
    check(editor_.session.new_document().ok, "empty document fixture");
    sync_panels();
    settle();
    verify(false);
    capture("empty-dock");
    workspace_ = original_workspace;
    (void)workspace_docks_->restorePanels(original_panels);
    apply_layout();
    persist_layout();
    QFile report(output + QStringLiteral("/result.txt"));
    if (report.open(QIODevice::WriteOnly)) {
      report.write((failures.isEmpty() ? QStringLiteral("pass\n") : failures.join(u'\n') + u'\n').toUtf8());
      report.write(QStringLiteral("mean layout ms: %1\n").arg(mean_ms, 0, 'f', 3).toUtf8());
      report.write(native_input ? "input: native mouse/keyboard\n" : "input: visual-only button activation\n");
    }
    if (failures.isEmpty()) {
      std::fprintf(stderr, "dock header: PASS, result in %s\n", qPrintable(output));
    } else {
      std::fprintf(stderr, "dock header: FAIL, %lld failure(s), result in %s\n",
                   static_cast<long long>(failures.size()), qPrintable(output));
    }
    QApplication::exit(failures.isEmpty() ? 0 : 2);
  }
