    auto* zoom_in = status_bar_->findChild<QPushButton*>(QStringLiteral("CanvasZoomIn"));
    auto* zoom_out = status_bar_->findChild<QPushButton*>(QStringLiteral("CanvasZoomOut"));
    auto* zoom_fit = status_bar_->findChild<QPushButton*>(QStringLiteral("CanvasZoomFit"));
    auto* zoom_percent = status_bar_->findChild<QPushButton*>(QStringLiteral("CanvasZoomPercent"));
    for (auto* action : header_->menu_bar()->actions())
      if (action->menu()) hotkeys().bind_menu(action->menu(), QString(action->text()).remove(u'&'));
    const auto bind_button = [this](QAbstractButton* button, const QString& title, const QString& category) {
      if (!button) return;
      const auto id = button->objectName();
      install_hotkey_context(button, [id] { return id; });
      const bool manual = button == tool_rail_->move_tool() || button == tool_rail_->node_tool() || button == tool_rail_->corner_tool() ||
          button == tool_rail_->pen_tool() || button == tool_rail_->pencil_tool() || button == tool_rail_->pixel_select_tool() ||
          button == tool_rail_->shape_builder_tool() || button == tool_rail_->gradient_tool() ||
          button == tool_rail_->stroke_width_tool();
      if (!manual) {
        auto* action = new QAction(title, this); action->setObjectName(id); addAction(action);
        hotkeys().bind_action(action, category);
        connect(action, &QAction::triggered, button, [this, button] {
          if (!typing_context() && !ime_composing_ && button->isEnabled()) button->click();
        });
      }
      const auto base = button->toolTip();
      hotkeys().observe(button, [button, id, title, base] {
        const auto binding = hotkeys().binding(id); const auto heading = title + (binding.empty() ? QString{} : QStringLiteral(" · ") + binding.text());
        if (!attribute_tooltip(id).isEmpty()) bind_attribute_help(button, id, {}, heading);
        else button->setToolTip(heading + (base.contains(u'\n') ? '\n' + base.section(u'\n', 1) : base.contains(u'·') ? '\n' + base.section(u'·', 1).trimmed() : QString{}));
      });
    };
    const QString tools = QStringLiteral("Tools");
    bind_button(tool_rail_->move_tool(), QStringLiteral("Move / Select"), tools);
    bind_button(tool_rail_->node_tool(), QStringLiteral("Node"), tools);
    bind_button(tool_rail_->corner_tool(), QStringLiteral("Live Corner"), tools);
    bind_button(tool_rail_->pen_tool(), QStringLiteral("Pen"), tools);
    bind_button(tool_rail_->pencil_tool(), QStringLiteral("Pencil"), tools);
    bind_button(tool_rail_->paint_brush_tool(), QStringLiteral("Paint Brush"), tools);
    bind_button(tool_rail_->pixel_select_tool(), QStringLiteral("Pixel Select"), tools);
    bind_button(tool_rail_->fill_tool(), QStringLiteral("Fill"), tools);
    bind_button(tool_rail_->stroke_width_tool(), QStringLiteral("Stroke Width"), tools);
    bind_button(tool_rail_->shape_builder_tool(), QStringLiteral("Shape Builder"), tools);
    bind_button(tool_rail_->shape_tool(), QStringLiteral("Create Current Shape"), tools);
    bind_button(tool_rail_->gradient_tool(), QStringLiteral("Gradient"), tools);
    bind_button(tool_rail_->blend_tool(), QStringLiteral("Blend"), tools);
    bind_button(tool_rail_->point_cloud_tool(), QStringLiteral("Point Cloud Paint"), tools);
    bind_button(zoom_in, QStringLiteral("Zoom In"), QStringLiteral("Canvas Navigation"));
    bind_button(zoom_out, QStringLiteral("Zoom Out"), QStringLiteral("Canvas Navigation"));
    install_hotkey_context(zoom_fit, [] { return QStringLiteral("ZoomFitCanvas"); });
    install_hotkey_context(zoom_percent, [] { return QStringLiteral("Zoom100"); });
    install_hotkey_context(header_->search(), [] { return QStringLiteral("CommandSearch"); });
    // Flyout tool actions are routed by the canvas; the slot follows the remembered tool.
    const auto bind_flyout = [this](vecto::ui::windows::FlyoutToolButton* flyout, QMenu* menu,
                                    std::initializer_list<QStringView> ids) {
      install_hotkey_context(flyout, [flyout] { return flyout->defaultAction()->objectName(); });
      for (auto* action : menu->actions()) {
        const auto id = action->objectName();
        if (std::ranges::find(ids, QStringView{id}) == ids.end()) continue;
        action->setProperty("hotkeyId", id);
        action->setProperty("hotkeyBound", true);  // Canvas routing owns these contextual tool keys.
        const auto base = action->toolTip(); hotkeys().observe(action, [flyout, action, id, base] {
          const auto binding = hotkeys().binding(id);
          const auto title = hotkeys().commands()[id].title;
          action->setProperty("commandSearchShortcut", binding.empty() ? QString{} : binding.text());
          action->setToolTip(title + (binding.empty() ? QString{} : QStringLiteral(" · ") + binding.text()) + '\n' + (attribute_tooltip(id).isEmpty() ? base : attribute_tooltip(id)));
          if (flyout->defaultAction() == action) bind_attribute_help(flyout, id, {}, action->toolTip().section(u'\n', 0, 0));
        });
      }
    };
    bind_flyout(tool_rail_->text_tool(), tool_rail_->text_tool()->popupMenu(), {u"TextTool", u"ArtisticTextTool"});
    bind_flyout(tool_rail_->blob_knife_tool(), tool_rail_->blob_knife_tool()->popupMenu(), {u"BlobBrushTool", u"KnifeTool", u"TwirlTool"});
    for (auto* button : tool_rail_->findChildren<QAbstractButton*>(Qt::FindDirectChildrenOnly)) {
      if (button->property("hotkeyContextInstalled").toBool() || button->objectName().isEmpty()) continue;
      bind_button(button, attribute_tooltip(button->objectName()).isEmpty() ? button->toolTip().section(u'\n', 0, 0) : button->accessibleName(), tools);
    }
    for (auto* menu : findChildren<QMenu*>()) install_hotkey_menu_context(menu);
    hotkeys().observe(header_->search(), [this] {
      header_->search()->setToolTip(QStringLiteral("Search Commands · ") + hotkeys().binding("CommandSearch").text());
      if (command_palette_->popup()) command_palette_->popup()->refreshResults();
    });
