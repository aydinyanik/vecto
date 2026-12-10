  void run_property_flyout_smoke(const QString& output) {
    QDir().mkpath(output);
    QStringList failures, trace;
    const auto check = [&](bool ok, const char* name) {
      if (!ok) failures.push_back(QString::fromUtf8(name));
      return ok;
    };
    const auto finish = [&] {
      QFile report(output + QStringLiteral("/result.txt"));
      if (report.open(QIODevice::WriteOnly))
        report.write((failures.isEmpty() ? QStringLiteral("pass\n") : failures.join(u'\n') + u'\n').toUtf8());
      QFile events(output + QStringLiteral("/input-trace.txt"));
      if (events.open(QIODevice::WriteOnly)) events.write(trace.join(u'\n').toUtf8());
      QApplication::exit(failures.isEmpty() ? 0 : 2);
    };
    if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
               editor_.creation.create_cloner().ok, "fixture creation")) { finish(); return; }
    check(editor_.properties.set_properties({
        {std::string(vecto::core::kClonerDistribution), std::string("grid")},
        {std::string(vecto::core::kClonerGridCountX), 4.0},
        {std::string(vecto::core::kClonerGridCountY), 3.0},
        {std::string(vecto::core::kClonerGridSpacingX), 380.0},
        {std::string(vecto::core::kClonerGridSpacingY), 280.0}}).ok, "grid fixture properties");
    workspace_.right_dock_collapsed = false;
    workspace_.right_dock_width = 510;
    workspace_.object_manager_height = 150;
    workspace_.animation_mode = true;
    workspace_.timeline_expanded = false;
    resize(qRound(1920 / devicePixelRatioF()), qRound(1080 / devicePixelRatioF()));
    sync_panels(); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->cloner_attributes());
    canvas_->submit_scene(); canvas_->frame_selected();
    raise(); activateWindow();
    const auto native = reinterpret_cast<HWND>(winId());
    SetForegroundWindow(native);
    settle_compositor_for_capture();
    if (!check(GetForegroundWindow() == native, "preview owns foreground for native evidence")) {
      finish(); return;
    }
    check(externally_composed_native_widget(*this).save(output + "/shell-grid.png"), "native shell capture");
    attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->cloner_attributes()->child_transforms_page());
    settle_compositor_for_capture();
    int visible_keys{};
    for (auto* button : attributes_panel_->cloner_attributes()->child_transforms_page()->findChildren<QToolButton*>())
      if (button->isVisible() && button->property("animationKeyButton").toBool()) ++visible_keys;
    check(visible_keys >= 7, "Animation Mode exposes child transform keys");
    check(externally_composed_native_widget(*this).save(output + "/shell-child-transforms.png"), "native paired-key capture");
    attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->cloner_attributes());
    check(!findChild<QPushButton*>(QStringLiteral("ArtisticTextTool")) &&
          !findChild<QPushButton*>(QStringLiteral("FontManagerTool")), "no extra text rail buttons");
    const auto before = editor_.session.document();
    const auto click_at = [&](QWidget* widget, QPoint point) {
      if (!check(widget->visibleRegion().contains(point), "native mouse target is not clipped")) return;
      const auto local = mapFromGlobal(widget->mapToGlobal(point));
      POINT origin{};
      ClientToScreen(native, &origin);
      check(send_real_mouse_move(QPoint(origin.x + qRound(local.x()*devicePixelRatioF()),
          origin.y + qRound(local.y()*devicePixelRatioF()))), "native mouse move");
      drain_native_input();
      const auto* under = QApplication::widgetAt(QCursor::pos());
      trace << QStringLiteral("target=%1 hit=%2 cursor=%3,%4").arg(widget->objectName(),
          under ? under->objectName() : QStringLiteral("none")).arg(QCursor::pos().x()).arg(QCursor::pos().y());
      if (!check(under == widget || (under && widget->isAncestorOf(under)), "native target retains pointer")) return;
      check(send_real_mouse_button(true), "native mouse press"); drain_native_input();
      trace << QStringLiteral("menu after down=%1").arg(tool_rail_->text_tool()->popupMenu()->isVisible());
      check(send_real_mouse_button(false), "native mouse release"); drain_native_input();
      trace << QStringLiteral("menu after up=%1").arg(tool_rail_->text_tool()->popupMenu()->isVisible());
    };
    click_at(tool_rail_->text_tool(), QPoint(tool_rail_->text_tool()->width()-2,tool_rail_->text_tool()->height()-3));
    auto* menu = tool_rail_->text_tool()->popupMenu();
    if (!check(menu->isVisible() && menu->actions().size() == 3, "native text corner expands flyout")) {
      finish(); return;
    }
    settle_compositor_for_capture();
    check(externally_composed_native_widget(*this).save(output + "/shell-text-flyout.png"), "native flyout capture");
    click_at(menu, menu->actionGeometry(tool_rail_->text_tool()->artisticAction()).center());
    check(canvas_->artistic_text_tool_active() &&
          tool_rail_->text_tool()->defaultAction() == tool_rail_->text_tool()->artisticAction(), "native Artistic Text selection");
    check(editor_.session.document() == before, "flyout tool activation leaves intent unchanged");
    click_at(tool_rail_->text_tool(), QPoint(8,tool_rail_->text_tool()->height()/2));
    check(canvas_->artistic_text_tool_active(), "quick click repeats Artistic Text");
    click_at(tool_rail_->text_tool(), QPoint(tool_rail_->text_tool()->width()-2,tool_rail_->text_tool()->height()-3));
    click_at(menu, menu->actionGeometry(tool_rail_->text_tool()->fontManagerAction()).center());
    check(font_manager_ && font_manager_->isVisible(), "native Font Manager menu dispatch");
    check(tool_rail_->text_tool()->defaultAction() == tool_rail_->text_tool()->artisticAction(), "Font Manager keeps remembered text tool");
    if (font_manager_) font_manager_->hide();
    // Search must activate Text explicitly, even when the button remembers Artistic.
    bool explicit_text{};
    for (auto& entry : command_palette_->command_search_entries()) {
      if (entry.candidate.key == "tool:TextTool") {
        entry.activate(); explicit_text = true; break;
      }
    }
    check(explicit_text && canvas_->text_tool_active() && !canvas_->artistic_text_tool_active(),
          "command search Text does not invoke remembered Artistic tool");
    check(editor_.session.document() == before, "font/tool navigation does not mutate intent");
    finish();
  }
