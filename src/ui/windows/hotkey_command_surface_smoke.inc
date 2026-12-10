  {
    const auto& catalog = hotkeys().commands();
    const auto preset = [&](const QString& id, const QString& title, const QString& caption) {
      const auto actions = findChildren<QAction*>(id);
      require(actions.size() == 2 && catalog.contains(id) && catalog.value(id).title == title,
              "perspective presets have descriptive command names shared by both creation menus");
      for (const auto* action : actions)
        require(action->text() == caption && action->property("hotkeyId").toString() == id,
                "compact preset captions bind the same command identity in both menus");
      require(std::ranges::none_of(catalog, [&](const auto& command) { return command.title == caption; }),
              "preset values do not appear as standalone shortcut names");
    };
    preset(QStringLiteral("PerspectiveGridSize12"), QStringLiteral("Perspective Grid Size: 12 units"), QStringLiteral("12 units"));
    preset(QStringLiteral("PerspectiveGuideExtent240"), QStringLiteral("Perspective Guide Extent: 240 units"), QStringLiteral("240 units"));

    auto* recent = findChild<QMenu*>(QStringLiteral("OpenRecentMenu"));
    require(recent, "recent files menu is available for shortcut catalog checks");
    QSettings settings;
    const auto settings_key = QStringLiteral("files/recentDocuments");
    const auto saved_paths = settings.value(settings_key);
    const auto path = QDir::homePath() + QStringLiteral("/hotkey-catalog-check.vecto");
    settings.setValue(settings_key, QStringList{path});
    recent->aboutToShow(); QApplication::processEvents();
    const auto* entry = recent->actions().front();
    const bool path_excluded = entry->data().toString() == path && entry->property("hotkeyId").toString().isEmpty() &&
        std::ranges::none_of(catalog, [&](const auto& command) { return command.title.contains(path); });
    const auto* clear = recent->findChild<QAction*>(QStringLiteral("ClearRecentFilesAction"));
    const bool clear_bound = clear && clear->property("hotkeyId").toString() == QStringLiteral("ClearRecentFilesAction");
    settings.remove(settings_key);
    recent->aboutToShow(); QApplication::processEvents();
    const bool placeholder_excluded = !catalog.contains(QStringLiteral("OpenRecentPlaceholder")) &&
        recent->actions().front()->property("hotkeyId").toString().isEmpty();
    if (saved_paths.isValid()) settings.setValue(settings_key, saved_paths);
    recent->aboutToShow(); QApplication::processEvents();
    require(path_excluded && placeholder_excluded && clear_bound,
            "recent file paths and placeholders stay out of shortcuts while Clear Recent Files remains assignable");
  }
  {
    (void)timeline_->transport()->graphEditor(); QApplication::processEvents();
    for (const auto* name : {"timelinePlay", "timelineLoop", "timelinePosition", "timelineSetKey",
                            "fcurveFrameAll", "nodeGraphFrameAll", "ObjectManagerLock",
                            "AlignmentButton", "TransformButton", "SnappingToggle"}) {
      auto* button = findChild<QAbstractButton*>(QString::fromLatin1(name));
      require(button && button->property("hotkeyContextInstalled").toBool(),
              qPrintable(QStringLiteral("command has Set shortcut context: ") + QString::fromLatin1(name)));
    }
    auto* play = findChild<QAbstractButton*>(QStringLiteral("timelinePlay"));
    const auto position = play->rect().center();
    QContextMenuEvent context(QContextMenuEvent::Mouse, position, play->mapToGlobal(position));
    QApplication::sendEvent(play, &context);
    auto* menu = play->findChild<QMenu*>(QStringLiteral("HotkeyContextMenu"));
    require(menu && menu->findChild<QAction*>(QStringLiteral("SetHotkeyContextAction")) && !editor_.timeline.playing(),
            "playbar right-click offers Set shortcut without starting playback");
    menu->close(); QApplication::processEvents();
    const auto saved = hotkeys().presets();
    const auto frame = editor_.timeline.current_frame();
    auto bindings = hotkeys().bindings(); bindings["timelinePlay"] = {Qt::Key_F10, {}};
    const auto applied = hotkeys().apply(bindings);
    canvas_->setFocus(); key(canvas_, Qt::Key_F10);
    const bool started = editor_.timeline.playing();
    key(canvas_, Qt::Key_F10);
    const bool stopped = !editor_.timeline.playing();
    (void)editor_.timeline.set_playing(false); (void)editor_.timeline.set_current_frame(frame); timeline_->transport()->refresh();
    const bool restored = hotkeys().apply_presets(saved).isEmpty();
    require(restored, "restore playback shortcut preset");
    require(applied.isEmpty(), qPrintable(QStringLiteral("apply full discovered command catalog: ") + applied));
    require(started && stopped, "remapped playbar shortcut starts and pauses playback from the canvas");
  }
  {
    QSet<QString> menu_ids;
    for (auto* category : creation_bar_->categories()) menu_ids.insert(category->property("hotkeyId").toString());
    require(!menu_ids.contains(QString{}) && menu_ids.size() == static_cast<qsizetype>(creation_bar_->categories().size()),
            "creation menus have distinct shortcut identities");
    const auto saved = hotkeys().presets();
    const auto before = hotkeys().bindings();
    const auto first_id = creation_bar_->categories()[0]->property("hotkeyId").toString();
    const auto second_id = creation_bar_->categories()[1]->property("hotkeyId").toString();
    auto bindings = before;
    bindings[first_id] = {Qt::Key_F11, {}};
    bindings[second_id] = {Qt::Key_F12, {}};
    const auto applied = hotkeys().apply(bindings);
    bool independent = hotkeys().binding(first_id) == bindings[first_id] &&
                       hotkeys().binding(second_id) == bindings[second_id];
    for (std::size_t i = 2; i < creation_bar_->categories().size(); ++i) {
      const auto id = creation_bar_->categories()[i]->property("hotkeyId").toString();
      independent &= hotkeys().binding(id) == before.value(id);
    }
    const auto previous_cursor = QCursor::pos();
    auto* screen = QApplication::screenAt(canvas_->mapToGlobal(canvas_->rect().center()));
    if (!screen) screen = QApplication::primaryScreen();
    const auto available = screen->availableGeometry();
    const auto cursor = available.topLeft() + QPoint(80, 80);
    QCursor::setPos(cursor);
    bool correct_menus = applied.isEmpty(), at_cursor = applied.isEmpty();
    if (applied.isEmpty()) for (std::size_t i = 0; i < 2; ++i) {
      canvas_->setFocus(); key(canvas_, i == 0 ? Qt::Key_F11 : Qt::Key_F12);
      auto* opened = creation_bar_->categories()[i]->popupMenu();
      correct_menus &= opened->isVisible();
      for (std::size_t other = 0; other < creation_bar_->categories().size(); ++other)
        if (other != i) correct_menus &= !creation_bar_->categories()[other]->popupMenu()->isVisible();
      const QPoint expected{
          std::clamp(cursor.x(), available.left(), std::max(available.left(), available.right() - opened->width() + 1)),
          std::clamp(cursor.y(), available.top(), std::max(available.top(), available.bottom() - opened->height() + 1))};
      at_cursor &= (opened->pos() - expected).manhattanLength() <= 2;
      opened->close(); QApplication::processEvents();
    }
    QCursor::setPos(previous_cursor);
    const bool restored = hotkeys().apply_presets(saved).isEmpty();
    require(restored, "restore creation menu shortcuts");
    require(applied.isEmpty(), qPrintable(QStringLiteral("assign distinct creation menu shortcuts: ") + applied));
    require(independent, "assigning a creation menu shortcut leaves the other creation menus independent");
    require(correct_menus && at_cursor, "each creation menu shortcut opens its own menu at the mouse cursor");
  }

  {
    const auto daily_key = [](QWidget* target, int code, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
      for (const auto type : {QEvent::ShortcutOverride, QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent event(type, code, modifiers); QApplication::sendEvent(target, &event);
      }
    };
    require(hotkeys().validate_bindings(hotkeys().bindings()).isEmpty(), "daily default shortcut scopes do not conflict");
    canvas_->setFocus();
    daily_key(canvas_, Qt::Key_B);
    require(tool_rail_->paint_brush_tool()->isChecked(), "B activates Paint Brush");
    daily_key(canvas_, Qt::Key_W);
    require(tool_rail_->blend_tool()->isChecked(), "W activates Blend");
    daily_key(canvas_, Qt::Key_W, Qt::ShiftModifier);
    require(tool_rail_->stroke_width_tool()->isChecked(), "Shift W activates Stroke Width");
    daily_key(canvas_, Qt::Key_Q, Qt::ShiftModifier);
    require(editor_.evaluation.canvas_isolation().mode == CanvasIsolationMode::selected, "Shift Q isolates selection");
    daily_key(canvas_, Qt::Key_Q, Qt::ShiftModifier);
    daily_key(canvas_, Qt::Key_Q, Qt::ControlModifier | Qt::ShiftModifier);
    require(editor_.evaluation.canvas_isolation().mode == CanvasIsolationMode::hierarchies, "Ctrl Shift Q isolates hierarchy");
    daily_key(canvas_, Qt::Key_Q, Qt::ControlModifier | Qt::ShiftModifier);
    daily_key(canvas_, Qt::Key_F5);
    auto* output = findChild<QDialog*>(QStringLiteral("OutputPanel"));
    require(output && output->isVisible(), "F5 opens Render Settings");
    QTemporaryDir render_directory;
    require(render_directory.isValid(), "temporary render destination");
    output->findChild<QLineEdit*>(QStringLiteral("OutputPath"))->setText(
        render_directory.filePath(QStringLiteral("{artboard}-{setting}")));
    output->close(); activateWindow(); canvas_->setFocus(); QApplication::processEvents();
    daily_key(canvas_, Qt::Key_M, Qt::ControlModifier);
    require(output->isVisible() && output->findChild<QListWidget*>(QStringLiteral("OutputWaitingJobs"))->count() == 1,
            "Ctrl M opens Render Settings and queues the output");
    require(QDir(render_directory.path()).entryList(QDir::Files).isEmpty(), "Add to Queue does not render an idle queue");
    output->findChild<QPushButton*>(QStringLiteral("ClearWaitingOutputs"))->click();
    output->close(); activateWindow(); canvas_->activate_move_tool(false); canvas_->setFocus(); QApplication::processEvents();
    auto* next = findChild<QPushButton*>(QStringLiteral("timelineNextKey"));
    require(next && next->toolTip().contains(QStringLiteral("selected tracks")) && next->toolTip().contains('K'),
            "production transport tooltip includes its behavior and hotkey");
    QHelpEvent hover(QEvent::ToolTip, next->rect().center(), next->mapToGlobal(next->rect().center()));
    QApplication::sendEvent(next, &hover); QApplication::processEvents();
    require(QToolTip::text().contains(QStringLiteral("selected tracks")), "production hover delivers shortcut help");
    QToolTip::hideText();
  }
