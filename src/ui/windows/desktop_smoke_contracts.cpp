// Windows desktop harness UI contracts: the latest UI contract, the application
// menu contract and the Attributes tab contract.
#include "desktop_harness_window.hpp"
#include "ui_theme_colors.hpp"

#ifdef _WIN32

namespace vecto_desktop {

bool DesktopHarnessWindow::exercise_latest_ui_contract() {
  const QString theme = vecto::ui::windows::product_theme();
  // product_theme() holds the rules authored in the Dark palette after the
  // shared neutral desaturation. Derive each expected rule through that same
  // helper instead of hard-coding the converted colors.
  const auto has_rule = [&theme](const char* authored) {
    return theme.contains(vecto::ui::windows::neutral_theme_style(QString::fromUtf8(authored)));
  };
  const bool menu_bar_rule = has_rule("QMenuBar{background:#1C1F23");
  const bool header_rule = has_rule("#header{background:#1C1F23");
  const bool context_rule =
      has_rule("#contextToolbar,QFrame#contextToolbarActions{background:#1F2326");
  const bool header_input_rule = has_rule("#header>QLineEdit{background:#191C1F");
  const bool header_label_rule = has_rule("#header>QLabel{background:transparent");
  const bool input_rule =
      has_rule("QLineEdit,QPlainTextEdit,QDoubleSpinBox,QTreeWidget{background:#191A18");
  const bool timeline_rule = has_rule("#timeline{background:#1E2125");
  const bool mode_rail_hover_rule = has_rule("#timelineModeRail QPushButton:hover{background:#2D2E2A");
  const auto canvas_background = vecto::renderer::kCanvasBackground;
  const bool canvas_background_ok =
      canvas_background == vecto::core::Color{13, 13, 13, 255};
  const bool colors = menu_bar_rule && header_rule && context_rule && header_input_rule &&
      header_label_rule && input_rule && timeline_rule && mode_rail_hover_rule &&
      canvas_background_ok;
  if (!colors) {
    std::fprintf(stderr,
        "latest UI colors: menubar=%d header=%d context=%d header_input=%d header_label=%d "
        "input=%d timeline=%d mode_rail_hover=%d canvas=%d (%.4f,%.4f,%.4f,%.4f)\n",
        menu_bar_rule, header_rule, context_rule, header_input_rule, header_label_rule,
        input_rule, timeline_rule, mode_rail_hover_rule, canvas_background_ok,
        canvas_background.red, canvas_background.green, canvas_background.blue,
        canvas_background.alpha);
  }
  // Icon tints follow IconButtonState::apply(): the authored color is
  // desaturated, then mapped to the active theme's ink.
  const auto icon_ink = [](const char* authored) {
    const QString source = vecto::ui::windows::neutral_theme_style(QString::fromLatin1(authored));
    return vecto::ui::windows::theme_ink_color(QColor(source));
  };
  auto icon_has_color = [](const QAbstractButton& button, QColor color) {
    const QImage image = button.icon().pixmap(button.iconSize()).toImage().convertToFormat(
        QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) for (int x = 0; x < image.width(); ++x) {
      const QColor pixel = image.pixelColor(x, y);
      if (pixel.alpha() && pixel.red() == color.red() && pixel.green() == color.green() &&
          pixel.blue() == color.blue()) return true;
    }
    return false;
  };
  QPushButton icon_probe;
  set_icon_button(&icon_probe, u"save", QStringLiteral("Icon state probe"));
  const bool normal_icon = icon_has_color(icon_probe, icon_ink("#CCCCCC"));
  QEvent enter(QEvent::Enter);
  QApplication::sendEvent(&icon_probe, &enter);
  const bool hover_icon = icon_has_color(icon_probe, icon_ink("#FFFFFF"));
  QKeyEvent space_press(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
  QApplication::sendEvent(&icon_probe, &space_press);
  const bool pressed_icon = icon_has_color(icon_probe, icon_ink("#D48643"));
  QKeyEvent space_release(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
  QApplication::sendEvent(&icon_probe, &space_release);
  QPushButton tool_probe;
  tool_probe.setCheckable(true);
  set_icon_button(&tool_probe, u"type", QStringLiteral("Tool state probe"),
                  kToolRailIconSize, true);
  tool_probe.setChecked(true);
  // Checked tool rail buttons use the brighter rail accent.
  const bool checked_icon = icon_has_color(tool_probe, icon_ink("#FBAA2B"));
  auto crisp_icon_at_dpr = [](qreal dpr) {
    const QPixmap pixmap = ui_icon_pixmap(u"type", kToolRailIconSize,
                                           QByteArrayLiteral("#CCCCCC"), dpr);
    const QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);
    if (image.size() != QSize(qRound(kToolRailIconSize.width() * dpr),
                              qRound(kToolRailIconSize.height() * dpr)) ||
        std::abs(pixmap.devicePixelRatio() - dpr) > 1e-9) return false;
    const int y = qRound(image.height() * 0.5);
    int covered{}, fully_covered{}, transitions{};
    bool inside = false;
    for (int x = 0; x < image.width(); ++x) {
      const int alpha = image.pixelColor(x, y).alpha();
      covered += alpha > 0 ? 1 : 0;
      fully_covered += alpha == 255 ? 1 : 0;
      if ((alpha > 0) != inside) { inside = alpha > 0; ++transitions; }
    }
    const bool sharp = covered >= 2 && fully_covered >= 1 && transitions == 2;
    if (!sharp) std::fprintf(stderr,
        "icon DPR edge failed: dpr=%.2f physical=%dx%d covered=%d full=%d transitions=%d\n",
        dpr, image.width(), image.height(), covered, fully_covered, transitions);
    return sharp;
  };
  const bool crisp_icons = crisp_icon_at_dpr(1.0) && crisp_icon_at_dpr(1.5) &&
      crisp_icon_at_dpr(2.0);
  auto rendered_center = [this](QWidget& probe, QString name, QSize size) {
    probe.setParent(this); probe.setObjectName(std::move(name)); probe.resize(size);
    probe.ensurePolished(); probe.show();
    QImage image(size, QImage::Format_ARGB32); image.fill(Qt::transparent);
    QPainter painter(&image); probe.render(&painter); painter.end(); probe.hide();
    return image.pixelColor(size.width() / 2, size.height() / 2);
  };
  QFrame panel_probe, timeline_probe;
  QLineEdit input_probe;
  // Rendered surfaces use the authored rule color mapped into the active theme.
  const auto surface_color = [](const char* authored) {
    return vecto::ui::windows::neutral_theme_color(QColor(QString::fromLatin1(authored)));
  };
  const QColor panel_actual = rendered_center(panel_probe, QStringLiteral("rightDock"), {40, 24});
  const QColor input_actual = rendered_center(input_probe, QStringLiteral("inputProbe"), {80, 30});
  const QColor timeline_actual =
      rendered_center(timeline_probe, QStringLiteral("timeline"), {40, 24});
  const QColor panel_expected = surface_color("#1C1F23");
  const QColor input_expected = surface_color("#191A18");
  const QColor timeline_expected = surface_color("#1E2125");
  const bool runtime_colors = panel_actual.rgb() == panel_expected.rgb() &&
      input_actual.rgb() == input_expected.rgb() &&
      timeline_actual.rgb() == timeline_expected.rgb();
  if (!runtime_colors) {
    std::fprintf(stderr,
        "latest UI runtime colors: panel=%s/%s input=%s/%s timeline=%s/%s (actual/expected)\n",
        qPrintable(panel_actual.name()), qPrintable(panel_expected.name()),
        qPrintable(input_actual.name()), qPrintable(input_expected.name()),
        qPrintable(timeline_actual.name()), qPrintable(timeline_expected.name()));
  }
  // The mode switch lives in the context toolbar's action row
  // (ContextToolbar::create_actions), not on the native canvas. It is the
  // row's first widget, inside the row's frame and content margin; it shows
  // only for a selection the select tool can box or handle.
  const auto* canvas_mode = canvas_->canvas_mode_control();
  auto* canvas_mode_parent = canvas_mode ? canvas_mode->parentWidget() : nullptr;
  const int canvas_mode_left = canvas_mode_parent && canvas_mode_parent->layout()
      ? canvas_mode_parent->contentsRect().left() +
            canvas_mode_parent->layout()->contentsMargins().left()
      : -1;
  const bool canvas_mode_placed = canvas_mode_parent &&
      canvas_mode_parent->objectName() == QStringLiteral("contextToolbarActions") &&
      (!canvas_mode->isVisible() || canvas_mode->x() == canvas_mode_left);
  const bool canvas_mode_control = canvas_mode &&
      canvas_mode->objectName() == QStringLiteral("canvasModeSwitch") &&
      canvas_mode_placed &&
      canvas_mode->cursor() == system_cursor(Qt::PointingHandCursor);
  if (!canvas_mode_control) {
    std::fprintf(stderr,
        "latest UI canvas mode: found=%d parent=%s visible=%d pos=%d,%d cursor=%d\n",
        canvas_mode != nullptr,
        canvas_mode_parent ? qPrintable(canvas_mode_parent->objectName()) : "-",
        canvas_mode && canvas_mode->isVisible(),
        canvas_mode ? canvas_mode->x() : -1, canvas_mode ? canvas_mode->y() : -1,
        canvas_mode ? static_cast<int>(canvas_mode->cursor().shape()) : -1);
  }
  const bool category_controls = std::ranges::all_of(creation_bar_->categories(), [](const auto* category) {
    return category && category->popupMenu() &&
        category->font().weight() >= QFont::DemiBold &&
        category->width() >= category->sizeHint().width();
  });
  QMenu object_menu_probe(this);
  populate_default_object_menu(object_menu_probe, editor_, [] {}, [](QString) {});
  QStringList object_commands;
  for (const auto* action : object_menu_probe.actions())
    if (!action->isSeparator()) object_commands.push_back(action->text());
  // Copy, Paste, Duplicate and Create Instance share the Copy & Duplicate
  // submenu; Delete stays the final object command.
  QStringList clipboard_commands;
  if (const auto* clipboard = object_menu_probe.findChild<QMenu*>(
          QStringLiteral("CopyDuplicateObjectMenu"))) {
    for (const auto* action : clipboard->actions())
      if (!action->isSeparator()) clipboard_commands.push_back(action->text());
  }
  const bool object_menu_contract = clipboard_commands == QStringList{
      QStringLiteral("Copy"), QStringLiteral("Paste"),
      QStringLiteral("Duplicate"), QStringLiteral("Create Instance")} &&
      !object_commands.isEmpty() && object_commands.back() == QStringLiteral("Delete");
  if (!object_menu_contract) {
    std::fprintf(stderr, "latest UI object menu: top=[%s] clipboard=[%s]\n",
        qPrintable(object_commands.join(QStringLiteral(" | "))),
        qPrintable(clipboard_commands.join(QStringLiteral(" | "))));
  }
  const bool style_states =
      theme.section(QStringLiteral("#timelineModeRail QPushButton:checked{"), 1, 1)
          .section(QLatin1Char('}'), 0, 0)
          .contains(QStringLiteral("border:1px solid transparent;")) &&
      theme.section(QStringLiteral("QPushButton[iconButton='true']:checked{"), 1, 1)
          .section(QLatin1Char('}'), 0, 0)
          .contains(QStringLiteral("border:0;"));
  const bool rail_properties =
      tool_rail_->move_tool()->property("toolRailButton").toBool() &&
      tool_rail_->text_tool()->property("toolRailButton").toBool() &&
      tool_rail_->gradient_tool()->property("toolRailButton").toBool();
  // IconButtonState::apply() snaps each authored icon size to whole device
  // pixels for the button's DPR (25 -> 24 and 23 -> 22 at 1.5).
  const auto icon_size_matches = [](const QAbstractButton* button, QSize authored) {
    const QSize expected = vecto::ui::windows::pixel_exact_icon_size(
        authored, std::max<qreal>(1.0, button->devicePixelRatioF()));
    const bool ok = button->iconSize() == expected;
    if (!ok) {
      std::fprintf(stderr, "latest UI icon size: %s actual=%dx%d expected=%dx%d dpr=%.2f\n",
          qPrintable(button->objectName()), button->iconSize().width(),
          button->iconSize().height(), expected.width(), expected.height(),
          button->devicePixelRatioF());
    }
    return ok;
  };
  // Every button is checked so each mismatch is printed.
  bool icon_sizes = icon_size_matches(tool_rail_->move_tool(), kToolRailIconSize);
  icon_sizes &= icon_size_matches(tool_rail_->text_tool(), kToolRailIconSize);
  icon_sizes &= icon_size_matches(tool_rail_->gradient_tool(), kToolRailIconSize);
  icon_sizes &= !tool_rail_->gradient_tool()->icon().isNull();
  icon_sizes &= icon_size_matches(header_->new_button(), kIconButtonSize);
  icon_sizes &= icon_size_matches(dock_chrome_->collapse_button(), kIconButtonSize);
  const bool muted_buttons =
      dock_chrome_->collapse_button()->property("mutedDockButton").toBool() &&
      timeline_->toggle_button()->property("mutedDockButton").toBool();
  const bool tool_checks =
      tool_rail_->move_tool()->isChecked() == !canvas_->text_tool_active() &&
      tool_rail_->text_tool()->isChecked() == canvas_->text_tool_active();
  const bool icon_states = normal_icon && hover_icon && pressed_icon && checked_icon;
  const bool states = style_states && rail_properties && icon_sizes && muted_buttons &&
      tool_checks && icon_states && crisp_icons && runtime_colors &&
      canvas_mode_control && category_controls && object_menu_contract;
  if (!states) {
    std::fprintf(stderr,
        "latest UI states: style=%d rail_props=%d icon_sizes=%d muted=%d tool_checks=%d "
        "icons normal=%d hover=%d pressed=%d checked=%d runtime_colors=%d "
        "canvas_mode=%d categories=%d object_menu=%d\n",
        style_states, rail_properties, icon_sizes, muted_buttons, tool_checks,
        normal_icon, hover_icon, pressed_icon, checked_icon, runtime_colors,
        canvas_mode_control, category_controls, object_menu_contract);
  }
  const auto initial_mode = editor_.tools.widget_mode();
  // A text selection has no parameter handles, so the mode switch keeps the box
  // (CanvasModeSwitch::set_mode_applicability) and repeated Move/V cannot toggle it.
  // Text also hides the quick Stroke Width field (appearance_quick_fields.cpp).
  const bool text_selection = editor_.session.selection().primary &&
      editor_.session.document().find_text(*editor_.session.selection().primary);
  tool_rail_->text_tool()->click(); QApplication::processEvents();
  const bool text_active = canvas_->text_tool_active() && tool_rail_->text_tool()->isChecked();
  tool_rail_->move_tool()->click(); QApplication::processEvents();
  const bool text_to_move = !canvas_->text_tool_active() && tool_rail_->move_tool()->isChecked() &&
      editor_.tools.widget_mode() == initial_mode;
  tool_rail_->move_tool()->click(); QApplication::processEvents();
  const bool repeated_move = text_selection || editor_.tools.widget_mode() != initial_mode;
  tool_rail_->move_tool()->click(); QApplication::processEvents();
  tool_rail_->text_tool()->click(); QApplication::processEvents();
  tool_rail_->move_tool()->click(); QApplication::processEvents();
  const auto tap_key = [this](int code) {
    for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
      QKeyEvent event(type, code, Qt::NoModifier); QApplication::sendEvent(canvas_, &event);
    }
    QApplication::processEvents();
  };
  tap_key(Qt::Key_T);
  const bool t_activates_text = canvas_->text_tool_active() && tool_rail_->text_tool()->isChecked();
  tap_key(Qt::Key_V);
  const bool text_to_v = !canvas_->text_tool_active() && tool_rail_->move_tool()->isChecked() &&
      editor_.tools.widget_mode() == initial_mode;
  tap_key(Qt::Key_V);
  const bool repeated_v_toggles = text_selection || editor_.tools.widget_mode() != initial_mode;
  tap_key(Qt::Key_V);
  tap_key(Qt::Key_G);
  const bool gradient_keeps_quick_settings = !editor_.session.selection().primary ||
      !editor_.session.document().appearance.appearance_of(*editor_.session.selection().primary) ||
      (quick_fields_->fill()->isVisible() && quick_fields_->stroke()->isVisible() &&
       (text_selection || quick_fields_->stroke_width()->isVisible()));
  const bool gradient_active = canvas_->gradient_tool_active() &&
      tool_rail_->gradient_tool()->isChecked();
  const bool gradient_bar_placed = gradient_context_->isVisible() &&
      gradient_context_->parentWidget() == canvas_ &&
      gradient_context_->pos() == QPoint(12, 12);
  // Fill gradient types come from FillSettingsControls::populateMaterialTypes
  // (13 types); the gradient bar's noise card lists 17 families, Curl Flow included.
  const int gradient_type_count = gradient_context_->type()->count();
  const auto* noise_family = gradient_context_->noise_settings()->findChild<QComboBox*>(
      QStringLiteral("NoiseFamily"));
  const int noise_family_count = noise_family ? noise_family->count() : -1;
  const bool gradient_types = gradient_type_count == 13 &&
      gradient_context_->type()->findData(static_cast<int>(
          vecto::core::FillMaterialType::diamond_gradient)) >= 0 &&
      gradient_context_->type()->findData(static_cast<int>(
          vecto::core::FillMaterialType::noise)) >= 0;
  const bool noise_controls = noise_family_count == 17 &&
      gradient_context_->noise_settings()->findChild<QDoubleSpinBox*>(
          QStringLiteral("NoiseContrast"));
  if (!gradient_active || !gradient_bar_placed || !gradient_keeps_quick_settings ||
      !gradient_types || !noise_controls) {
    std::fprintf(stderr,
        "latest UI gradient: active=%d bar=%d (visible=%d pos=%d,%d) quick=%d "
        "types=%d (%d) noise=%d (%d families)\n",
        gradient_active, gradient_bar_placed, gradient_context_->isVisible(),
        gradient_context_->pos().x(), gradient_context_->pos().y(),
        gradient_keeps_quick_settings, gradient_types, gradient_type_count,
        noise_controls, noise_family_count);
  }
  const bool g_activates_gradient = gradient_active && gradient_bar_placed &&
      gradient_keeps_quick_settings && gradient_types && noise_controls &&
      gradient_context_->cursor() == system_cursor(Qt::ArrowCursor) &&
      gradient_context_->testAttribute(Qt::WA_NoMousePropagation) &&
      gradient_context_->type()->cursor() == system_cursor(Qt::ArrowCursor) &&
      static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(
          gradient_context_->noise_settings()->findChild<QDoubleSpinBox*>(
              QStringLiteral("NoiseScale")))->fieldLabel() == QStringLiteral("Scale") &&
      gradient_context_->sdf_distance()->fieldLabel() == QStringLiteral("Distance") &&
      gradient_context_->sdf_offset_x()->fieldLabel() == QStringLiteral("Offset X") &&
      gradient_context_->sdf_offset_y()->fieldLabel() == QStringLiteral("Offset Y") &&
      gradient_context_->sdf_source() && gradient_context_->sdf_distance() && gradient_context_->sdf_offset_x() &&
      gradient_context_->sdf_offset_y() && gradient_context_->appearance_settings()->isVisible() &&
      gradient_context_->appearance_settings()->property("iconButton").toBool() &&
      !gradient_context_->appearance_settings()->icon().isNull();
  const auto applied_gradient_type = canvas_->gradient_tool_type();
  const auto preview_gradient_type = applied_gradient_type ==
          vecto::core::FillMaterialType::diamond_gradient
      ? vecto::core::FillMaterialType::noise
      : vecto::core::FillMaterialType::diamond_gradient;
  const auto gradient_preview_document =
      vecto::core::DocumentCodec::encode(editor_.session.document());
  const auto gradient_preview_history = editor_.session.undo_size();
  canvas_->preview_gradient_tool_type(preview_gradient_type);
  QApplication::processEvents();
  const bool gradient_preview_live =
      canvas_->gradient_tool_type() == preview_gradient_type;
  canvas_->revert_gradient_tool_type_preview();
  QApplication::processEvents();
  const bool gradient_preview_reverts =
      canvas_->gradient_tool_type() == applied_gradient_type &&
      vecto::core::DocumentCodec::encode(editor_.session.document()) ==
          gradient_preview_document &&
      editor_.session.undo_size() == gradient_preview_history &&
      !editor_.session.transaction_active();
  canvas_->cancel_gradient_tool_type_preview();
  tap_key(Qt::Key_V);
  const bool gradient_to_v = !canvas_->gradient_tool_active() &&
      tool_rail_->move_tool()->isChecked() && !gradient_context_->isVisible();
  const bool tool_transitions = text_active && text_to_move && repeated_move &&
      t_activates_text && text_to_v && repeated_v_toggles &&
      g_activates_gradient && gradient_preview_live && gradient_preview_reverts &&
      gradient_to_v && editor_.tools.widget_mode() == initial_mode;
  if (!tool_transitions) {
    std::fprintf(stderr,
        "latest UI tools: text=%d text_to_move=%d repeated_move=%d t_key=%d text_to_v=%d "
        "repeated_v=%d g_key=%d preview=%d preview_reverts=%d gradient_to_v=%d mode_restored=%d\n",
        text_active, text_to_move, repeated_move, t_activates_text, text_to_v,
        repeated_v_toggles, g_activates_gradient, gradient_preview_live,
        gradient_preview_reverts, gradient_to_v,
        editor_.tools.widget_mode() == initial_mode);
  }
  const auto layout = vecto::application::evaluate_layout(width(), height(), workspace_);
  const bool collapsed = layout.forced_right_collapse || workspace_.right_dock_collapsed;
  auto* objects_dock = workspace_docks_->panel(QStringLiteral("objects"));
  auto* attributes_dock = workspace_docks_->panel(QStringLiteral("attributes"));
  auto* objects_tabs = workspace_docks_->tabBarFor(QStringLiteral("objects"));
  auto* attribute_tabs_bar = workspace_docks_->tabBarFor(QStringLiteral("attributes"));
  // The collapsed right dock is a 40 px strip inside its 44 px reserved column
  // (DockChrome::place_right_dock).
  const bool stack = collapsed
      ? (!object_manager_->isVisible() && !attributes_panel_->isVisible() &&
         dock_chrome_->right_dock()->width() == 40)
      : (object_manager_->isVisible() && attributes_panel_->isVisible() &&
          objects_dock->x() == attributes_dock->x() &&
          objects_dock->width() == attributes_dock->width() &&
          objects_dock->geometry().bottom() < attributes_dock->y() &&
          objects_tabs->tabText(0) == QStringLiteral("Object Manager") &&
          objects_tabs->tabText(1) == QStringLiteral("Brushes") &&
          attribute_tabs_bar->tabText(0) == QStringLiteral("Attributes") &&
          !attribute_tabs_bar->tabIcon(0).isNull() && !attribute_tabs_bar->tabIcon(1).isNull() &&
         !attributes_panel_->findChild<QWidget*>(QStringLiteral("attributeEditorHeader")));
  QStringList attribute_tabs;
  for (int index = 0; index < attributes_panel_->tabs()->count(); ++index)
    attribute_tabs.push_back(attributes_panel_->tabs()->tabBar()->accessibleTabName(index));
  const bool node_selected = editor_.session.selection().primary.has_value();
  const int basic_index = attribute_tabs.indexOf(QStringLiteral("Basic"));
  const int object_index = attribute_tabs.indexOf(QStringLiteral("Object"));
  const int transform_index = attribute_tabs.indexOf(QStringLiteral("Transform"));
  const int appearance_index = attribute_tabs.indexOf(QStringLiteral("Appearance"));
  // Primitives own a Fields tab (parameter Field sockets) but never an
  // Effectors tab; text, blends and point sources do list Effectors.
  const bool primitive_selected = node_selected &&
      editor_.session.document().find_primitive(*editor_.session.selection().primary);
  const bool tab_contract = object_index >= 0 &&
      (!node_selected || (basic_index == 0 && transform_index == 1 &&
                          object_index > transform_index)) &&
      (appearance_index < 0 || appearance_index > transform_index) &&
      (!primitive_selected || !attribute_tabs.contains(QStringLiteral("Effectors")));
  if (!tab_contract) {
    std::fprintf(stderr, "latest UI attribute tabs: node=%d primitive=%d tabs=[%s]\n",
        node_selected, primitive_selected,
        qPrintable(attribute_tabs.join(QStringLiteral(" | "))));
  }
  if (!stack) {
    std::fprintf(stderr,
        "latest UI stack: collapsed=%d objects_visible=%d attributes_visible=%d "
        "right_dock_width=%d\n",
        collapsed, object_manager_->isVisible(), attributes_panel_->isVisible(),
        dock_chrome_->right_dock()->width());
  }
  const bool text_selected = editor_.session.selection().primary &&
      editor_.session.document().find_text(*editor_.session.selection().primary);
  bool text_layout = !text_selected || collapsed;
  if (text_selected && !collapsed) {
    auto* counts = attributes_panel_->slice002_controls()->findChild<QDoubleSpinBox*>(QStringLiteral("text.leading"));
    text_layout = quick_fields_->fill()->isVisible() && quick_fields_->stroke()->isVisible() &&
        attributes_panel_->text_attributes_scroll()->isVisible() && !attributes_panel_->slice001_controls()->isVisible() && counts &&
        counts->isVisible() && attributes_panel_->slice002_controls()->rect().contains(counts->geometry());
    const QSize restored_size = size(); resize(1280, 420); QApplication::processEvents();
    attributes_panel_->text_attributes_scroll()->ensureWidgetVisible(counts); QApplication::processEvents();
    const QRect counts_in_view(counts->mapTo(attributes_panel_->text_attributes_scroll()->viewport(), QPoint{}),
                               counts->size());
    text_layout &= attributes_panel_->isVisible() && attributes_panel_->text_attributes_scroll()->isVisible() &&
        attributes_panel_->text_attributes_scroll()->verticalScrollBar()->maximum() > 0 &&
        counts_in_view.intersects(attributes_panel_->text_attributes_scroll()->viewport()->rect());
    resize(restored_size); QApplication::processEvents();
  }
  if (!(colors && states && stack && tool_transitions && text_layout && tab_contract)) {
     std::fprintf(stderr, "latest UI smoke failed: colors=%d states=%d crisp=%d stack=%d tools=%d text=%d tabs=%d collapsed=%d\n",
                  colors, states, crisp_icons, stack, tool_transitions, text_layout,
                  tab_contract, collapsed);
  }
  return colors && states && stack && tool_transitions && text_layout && tab_contract;
}

bool DesktopHarnessWindow::exercise_application_menu_contract() {
  const auto menu_labels = [](const QMenu* menu) {
    QStringList labels;
    if (menu) {
      for (const auto* action : menu->actions())
        if (!action->isSeparator()) labels.push_back(action->text());
    }
    return labels;
  };
  // Other services append items to these menus (Close and Open Projects in
  // File, semantic selections in Select), so the required commands only need
  // to appear in this order.
  const auto contains_in_order = [](const QStringList& actual, const QStringList& required) {
    qsizetype next = 0;
    for (const auto& label : required) {
      const auto found = actual.indexOf(label, next);
      if (found < 0) return false;
      next = found + 1;
    }
    return true;
  };
  const auto menu_has_action = [](const QMenu* menu, const QAction* wanted) {
    if (!menu || !wanted) return false;
    std::vector<const QMenu*> pending{menu};
    while (!pending.empty()) {
      const QMenu* current = pending.back();
      pending.pop_back();
      for (const auto* action : current->actions()) {
        if (action == wanted) return true;
        if (const auto* submenu = action->menu()) pending.push_back(submenu);
      }
    }
    return false;
  };
  const auto joined = [](const QStringList& labels) {
    return labels.join(QStringLiteral(" | ")).toUtf8();
  };

  QStringList top_level;
  for (const auto* action : header_->menu_bar()->actions()) top_level.push_back(action->text());
  // Render exists only in builds with linked image/video output.
  const bool render_menu = findChild<QMenu*>(QStringLiteral("RenderMenu")) != nullptr;
  QStringList expected_top_level{
      QStringLiteral("File"), QStringLiteral("Edit"), QStringLiteral("Select"),
      QStringLiteral("Create")};
  if (render_menu) expected_top_level.push_back(QStringLiteral("Render"));
  expected_top_level.push_back(QStringLiteral("View"));
  expected_top_level.push_back(QStringLiteral("Help"));
  const bool top_level_ok = top_level == expected_top_level;

  const auto* file = findChild<QMenu*>(QStringLiteral("FileMenu"));
  const auto* edit = findChild<QMenu*>(QStringLiteral("EditMenu"));
  const auto* create = findChild<QMenu*>(QStringLiteral("CreateMenu"));
  const auto* select = findChild<QMenu*>(QStringLiteral("SelectMenu"));
  const QStringList file_labels = menu_labels(file);
  const QStringList edit_labels = menu_labels(edit);
  const QStringList select_labels = menu_labels(select);
  const QStringList create_labels = menu_labels(create);

  // Export moved to the Render menu; Place reads "Place (codec unavailable)"
  // in builds without linked image codecs.
  const bool file_place = file_labels.contains(QStringLiteral("Place…")) ||
      file_labels.contains(QStringLiteral("Place (codec unavailable)"));
  const bool file_ok = file_place && contains_in_order(file_labels, {
      QStringLiteral("New"), QStringLiteral("Open"), QStringLiteral("Open Recent"),
      QStringLiteral("Save"), QStringLiteral("Save As"), QStringLiteral("Print…"),
      QStringLiteral("Exit")});
  const bool edit_ok = contains_in_order(edit_labels, {
      QStringLiteral("Undo"), QStringLiteral("Redo"), QStringLiteral("Cut"),
      QStringLiteral("Copy"), QStringLiteral("Paste"), QStringLiteral("Delete"),
      QStringLiteral("Convert to Curves"), QStringLiteral("Settings…")}) &&
      application_menus_->delete_action() &&
      application_menus_->delete_action()->shortcut() == QKeySequence(QKeySequence::Delete);
  const bool select_ok = contains_in_order(select_labels, {
      QStringLiteral("Create Point Selection Tag"), QStringLiteral("Select All"),
      QStringLiteral("Invert Selection"), QStringLiteral("Pattern Select…"),
      QStringLiteral("Deselect All")});
  const bool create_ok = create_labels == QStringList{
      creation_actions_->create_artboard_action()->text(),
      creation_actions_->create_material_action()->text(),
      QStringLiteral("Motion Tracker"), QStringLiteral("Objects"), QStringLiteral("Modifiers"),
      QStringLiteral("Generators"), QStringLiteral("Effectors"), QStringLiteral("Fields"),
#ifdef VECTO_HAS_PHYSICS
      QStringLiteral("Physics"),
#endif
      QStringLiteral("FX"), QStringLiteral("Tags")};

  // Generators and modifiers sit in category submenus
  // (vecto::core::kModifierMenuGroups): Blend under Shapes & Paths, Connect
  // Nearest Points under Points & Connections.
  const auto* objects = findChild<QMenu*>(QStringLiteral("CreateObjectsMenu"));
  const auto* modifiers = findChild<QMenu*>(QStringLiteral("CreateModifiersMenu"));
  const auto* generators = findChild<QMenu*>(QStringLiteral("CreateGeneratorsMenu"));
  const auto* shape_generators = generators
      ? generators->findChild<QMenu*>(QStringLiteral("ShapeGeneratorsMenu")) : nullptr;
  const auto* point_generators = generators
      ? generators->findChild<QMenu*>(QStringLiteral("PointGeneratorsMenu")) : nullptr;
  const auto* structure_modifiers = modifiers
      ? modifiers->findChild<QMenu*>(QStringLiteral("StructureModifiersMenu")) : nullptr;
  const auto* blend_action = creation_actions_->create_blend_action();
  const auto* connect_nearest = findChild<QAction*>(QStringLiteral("CreateConnectNearestPoints"));
  const bool blend_ok = blend_action &&
      findChild<QAction*>(QStringLiteral("CreateBlend")) == blend_action &&
      !menu_has_action(objects, blend_action) &&
      menu_has_action(shape_generators, blend_action);
  const bool connect_ok = connect_nearest &&
      menu_has_action(point_generators, connect_nearest) &&
      !menu_has_action(structure_modifiers, connect_nearest);
  const bool objects_ok = objects && generators && structure_modifiers && blend_ok && connect_ok;

  QStringList missing_names;
  const auto require_menu = [this, &missing_names](const char* name) {
    if (!findChild<QMenu*>(QString::fromLatin1(name))) missing_names.push_back(QString::fromLatin1(name));
  };
  const auto require_action = [this, &missing_names](const char* name) {
    if (!findChild<QAction*>(QString::fromLatin1(name))) missing_names.push_back(QString::fromLatin1(name));
  };
  require_menu("OpenRecentMenu");
  require_menu("CreateGeneratorsMenu");
  require_action("PrintWindowAction");
  require_action("CreateCloner");
  require_action("CreateConnectNearestPoints");
  require_action("CreatePlainEffector");
  require_action("CreateRandomEffector");
  require_action("CreateLinearField");
  require_action("CreateNoiseField");
  require_action("AddGaussianBlur");
  require_action("AddDropShadow");
  // Place is a real command with linked image codecs, a placeholder otherwise.
  if (!findChild<QAction*>(QStringLiteral("Place")) &&
      !findChild<QAction*>(QStringLiteral("PlacePlaceholder"))) {
    missing_names.push_back(QStringLiteral("Place|PlacePlaceholder"));
  }
  const bool placeholders_ok = missing_names.isEmpty();

  // The quick fields bar spans the workspace's central area; the right-dock
  // toggle lives in the right dock's header strip (DockChrome::place_right_dock).
  const auto* central = workspace_docks_->centralWidget();
  const auto* collapse = dock_chrome_->collapse_button();
  const bool header_buttons_hidden = header_->new_button()->isHidden() &&
      header_->open_button()->isHidden() && header_->save_button()->isHidden() &&
      header_->undo_button()->isHidden() && header_->redo_button()->isHidden();
  const bool dock_buttons_hidden = dock_chrome_->narrower_button()->isHidden() &&
      dock_chrome_->wider_button()->isHidden() &&
      dock_chrome_->reset_workspace_button()->isHidden();
  const bool context_spans_central = context_->parentWidget() == central &&
      context_->x() == 0 && context_->width() == central->width();
  const bool collapse_placed = collapse->parentWidget() == dock_chrome_->right_dock() &&
      collapse->x() == dock_chrome_->right_dock()->width() - 38 &&
      collapse->isVisible() == dock_chrome_->right_dock()->isVisible();
  const bool compact_header_ok = header_buttons_hidden && dock_buttons_hidden &&
      context_spans_central && collapse_placed;

  // The rail flyout menu (shape_menu) is only a scripted fallback; the visible
  // catalog popup lists every primitive.
  std::size_t category_headers{};
  std::size_t primitive_entries{};
  bool shape_icons_ok = tool_rail_->shape_tool() && !tool_rail_->shape_tool()->icon().isNull();
  if (tool_rail_->shape_menu()) {
    for (const auto* action : tool_rail_->shape_menu()->actions()) {
      if (action->isSeparator()) {
        category_headers += !action->text().isEmpty() ? 1 : 0;
      } else {
        ++primitive_entries;
        shape_icons_ok &= !action->icon().isNull();
      }
    }
  }
  auto* catalog = tool_rail_->primitive_catalog();
  // The catalog has not been shown yet; settle its columns before measuring.
  if (catalog && catalog->layout()) catalog->layout()->activate();
  std::size_t catalog_headers{};
  std::vector<int> catalog_header_columns;
  const auto catalog_buttons = catalog ? catalog->findChildren<QToolButton*>() : QList<QToolButton*>{};
  if (catalog) {
    for (const auto* label : catalog->findChildren<QLabel*>()) {
      if (!label->property("primitiveCategoryHeader").toBool()) continue;
      ++catalog_headers;
      catalog_header_columns.push_back(label->mapTo(catalog, QPoint{}).x());
    }
  }
  std::ranges::sort(catalog_header_columns);
  catalog_header_columns.erase(std::unique(catalog_header_columns.begin(),
                                           catalog_header_columns.end()),
                               catalog_header_columns.end());
  const bool shape_labels_ok = category_headers == 4 && primitive_entries == 26 &&
      catalog && catalog->width() <= 400 &&
      catalog_headers == 4 && catalog_buttons.size() == 31 &&
      catalog_header_columns.size() == 2;
  if (!shape_labels_ok) {
    std::fprintf(stderr,
        "rail shape catalog: menu_headers=%zu menu_entries=%zu catalog_width=%d "
        "catalog_headers=%zu catalog_buttons=%lld columns=%zu\n",
        category_headers, primitive_entries, catalog ? catalog->width() : -1,
        catalog_headers, static_cast<long long>(catalog_buttons.size()),
        catalog_header_columns.size());
  }

  const auto* node_separator =
      tool_rail_->findChild<QFrame*>(QStringLiteral("NodeToolSeparator"));
  const auto* shape_separator =
      tool_rail_->findChild<QFrame*>(QStringLiteral("ShapeToolSeparator"));
  // Authored rail order (ToolRail constructor): Pixel Select follows Node,
  // and Fill follows Paint Brush.
  const std::pair<const QWidget*, QRect> rail_slots[]{
      {tool_rail_->node_tool(), QRect(4, 48, 40, 36)},
      {tool_rail_->pixel_select_tool(), QRect(4, 88, 40, 36)},
      {tool_rail_->corner_tool(), QRect(4, 128, 40, 36)},
      {node_separator, QRect(10, 170, 28, 1)},
      {tool_rail_->pen_tool(), QRect(4, 178, 40, 36)},
      {tool_rail_->pencil_tool(), QRect(4, 218, 40, 36)},
      {tool_rail_->paint_brush_tool(), QRect(4, 258, 40, 36)},
      {tool_rail_->fill_tool(), QRect(4, 298, 40, 36)},
      {tool_rail_->stroke_width_tool(), QRect(4, 338, 40, 36)},
      {tool_rail_->shape_builder_tool(), QRect(4, 378, 40, 36)},
      {tool_rail_->shape_tool(), QRect(4, 418, 40, 36)},
      {shape_separator, QRect(10, 460, 28, 1)},
      {tool_rail_->text_tool(), QRect(4, 468, 40, 36)},
      {tool_rail_->gradient_tool(), QRect(4, 508, 40, 36)},
      {tool_rail_->blend_tool(), QRect(4, 548, 40, 36)},
  };
  bool rail_geometry_ok = true;
  for (const auto& [widget, expected] : rail_slots) {
    if (widget && widget->geometry() == expected) continue;
    rail_geometry_ok = false;
    const QRect actual = widget ? widget->geometry() : QRect{};
    std::fprintf(stderr, "rail geometry %s: actual=%d,%d %dx%d expected=%d,%d %dx%d\n",
        widget ? qPrintable(widget->objectName()) : "(missing)",
        actual.x(), actual.y(), actual.width(), actual.height(),
        expected.x(), expected.y(), expected.width(), expected.height());
  }
  const bool rail_icons_ok = !tool_rail_->pencil_tool()->icon().isNull() &&
      !tool_rail_->stroke_width_tool()->icon().isNull() &&
      !tool_rail_->node_tool()->icon().isNull() && !tool_rail_->corner_tool()->icon().isNull() &&
      !tool_rail_->gradient_tool()->icon().isNull() && !tool_rail_->blend_tool()->icon().isNull();
  const bool shape_tool_ok = tool_rail_->shape_tool()->popupMode() == QToolButton::DelayedPopup &&
      tool_rail_->shape_tool()->defaultAction() != nullptr &&
      tool_rail_->shape_menu()->accessibleName() == QStringLiteral("Shape creation flyout");
  const bool pencil_context_ok = pencil_context_ &&
      pencil_context_->stabilizer_enabled() && pencil_context_->stabilizer_enabled()->isChecked() &&
      pencil_context_->lazy_radius() && pencil_context_->stabilizer_mode() &&
      pencil_context_->stabilizer_mode()->count() == 2 &&
      pencil_context_->smoothness() && pencil_context_->sculpt() && pencil_context_->close_path() &&
      pencil_cleanup_context_ && pencil_cleanup_context_->amount() &&
      pencil_cleanup_context_->apply_button();
  const bool shape_flyout_ok = shape_labels_ok && shape_icons_ok && rail_geometry_ok &&
      rail_icons_ok && shape_tool_ok && pencil_context_ok;

  const bool passed = top_level_ok && file_ok && edit_ok && select_ok && create_ok &&
      objects_ok && placeholders_ok && compact_header_ok && shape_flyout_ok;
  if (!passed) {
    std::fprintf(stderr,
        "application menu contract smoke failed: top=%d file=%d edit=%d select=%d "
        "create=%d objects=%d placeholders=%d header=%d rail=%d\n",
        top_level_ok, file_ok, edit_ok, select_ok, create_ok, objects_ok,
        placeholders_ok, compact_header_ok, shape_flyout_ok);
  }
  if (!top_level_ok) std::fprintf(stderr, "menu top level: [%s]\n", joined(top_level).constData());
  if (!file_ok) std::fprintf(stderr, "menu File: [%s]\n", joined(file_labels).constData());
  if (!edit_ok) std::fprintf(stderr, "menu Edit: [%s]\n", joined(edit_labels).constData());
  if (!select_ok) std::fprintf(stderr, "menu Select: [%s]\n", joined(select_labels).constData());
  if (!create_ok) std::fprintf(stderr, "menu Create: [%s]\n", joined(create_labels).constData());
  if (!objects_ok) {
    std::fprintf(stderr,
        "menu generators: objects=%d generators=%d shapes=%d points=%d structure=%d "
        "blend=%d connect=%d generator_groups=[%s]\n",
        objects != nullptr, generators != nullptr, shape_generators != nullptr,
        point_generators != nullptr, structure_modifiers != nullptr, blend_ok, connect_ok,
        joined(menu_labels(generators)).constData());
  }
  if (!placeholders_ok) {
    std::fprintf(stderr, "menu named entries missing: [%s]\n", joined(missing_names).constData());
  }
  if (!compact_header_ok) {
    std::fprintf(stderr,
        "compact header: header_buttons_hidden=%d dock_buttons_hidden=%d context=%d (x=%d w=%d "
        "central=%d) collapse=%d (x=%d dock_w=%d visible=%d dock_visible=%d)\n",
        header_buttons_hidden, dock_buttons_hidden, context_spans_central, context_->x(),
        context_->width(), central->width(), collapse_placed, collapse->x(),
        dock_chrome_->right_dock()->width(), collapse->isVisible(),
        dock_chrome_->right_dock()->isVisible());
  }
  if (!shape_flyout_ok) {
    std::fprintf(stderr,
        "rail components labels=%d shape-icons=%d geometry=%d icons=%d shape-tool=%d "
        "pencil-context=%d\n",
        shape_labels_ok, shape_icons_ok, rail_geometry_ok, rail_icons_ok, shape_tool_ok,
        pencil_context_ok);
  }
  return passed;
}

bool DesktopHarnessWindow::exercise_attribute_tabs_contract() {
  if (!editor_.session.selection().primary ||
      !editor_.session.document().find_primitive(*editor_.session.selection().primary)) return false;
  const auto rectangle = *editor_.session.selection().primary;
  auto labels = [this] {
    QStringList result;
    for (int index = 0; index < attributes_panel_->tabs()->count(); ++index)
      result.push_back(attributes_panel_->tabs()->tabBar()->accessibleTabName(index));
    return result;
  };
  // Each failed step is named so a run pinpoints the stale expectation.
  QStringList failed_steps;
  const auto check = [&failed_steps](bool ok, const char* step) {
    if (!ok) failed_steps.push_back(QString::fromLatin1(step));
    return ok;
  };
  // A rectangle has geometry output (Output) and parameter Field sockets
  // (Fields) besides its Basic, Transform, Object, Appearance and Custom pages.
  const QStringList rectangle_tabs = labels();
  const QStringList expected_rectangle_tabs{
      QStringLiteral("Basic"), QStringLiteral("Transform"), QStringLiteral("Object"),
      QStringLiteral("Output"), QStringLiteral("Appearance"), QStringLiteral("Fields"),
      QStringLiteral("Custom")};
  bool passed = check(rectangle_tabs == expected_rectangle_tabs, "rectangle tabs");
  passed &= check(attributes_panel_->tabs()->currentWidget() ==
                      attributes_panel_->object_attributes(),
                  "rectangle opens on Object");

  attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->transform_attributes());
  QApplication::processEvents();
  passed &= check(attributes_panel_->attribute_tab_memory_["primitive/0"] ==
                      AttributeTabId::transform,
                  "rectangle remembers Transform");

  // A remembered but inapplicable tab falls back to Object without erasing
  // the preference. Returning to the original type restores its own tab.
  // Groups now own an Appearance page, so Output (geometry output, which a
  // group lacks) is the inapplicable preference.
  attributes_panel_->attribute_tab_memory_["group"] = AttributeTabId::output;
  passed &= check(editor_.creation.create_group().ok, "create group");
  sync_panels();
  const QStringList group_tabs = labels();
  passed &= check(attributes_panel_->attribute_context_key_ == "group", "group context key");
  passed &= check(attributes_panel_->tabs()->currentWidget() ==
                      attributes_panel_->object_attributes(),
                  "group falls back to Object");
  passed &= check(attributes_panel_->attribute_tab_memory_["group"] ==
                      AttributeTabId::output,
                  "group keeps Output preference");
  passed &= check(group_tabs == QStringList{QStringLiteral("Basic"), QStringLiteral("Transform"),
                                            QStringLiteral("Object"), QStringLiteral("Appearance"),
                                            QStringLiteral("Custom")},
                  "group tabs");
  passed &= check(editor_.session.set_selection(rectangle).ok, "reselect rectangle");
  sync_panels();
  passed &= check(attributes_panel_->tabs()->currentWidget() ==
                      attributes_panel_->transform_attributes(),
                  "rectangle restores Transform");

  attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->appearance_attributes());
  QApplication::processEvents();
  passed &= check(attributes_panel_->attribute_tab_memory_["primitive/0"] ==
                      AttributeTabId::appearance,
                  "rectangle remembers Appearance");
  const auto group = editor_.session.document().groups().back().id;
  passed &= check(editor_.session.set_selection(group).ok, "select group");
  sync_panels();
  passed &= check(attributes_panel_->tabs()->currentWidget() ==
                      attributes_panel_->object_attributes(),
                  "group shows Object");
  passed &= check(editor_.session.set_selection(rectangle).ok, "select rectangle again");
  sync_panels();
  passed &= check(attributes_panel_->tabs()->currentWidget() ==
                      attributes_panel_->appearance_attributes(),
                  "rectangle restores Appearance");

  CollapsibleAttributeSection* coordinates{};
  for (auto* widget : attributes_panel_->tabs()->findChildren<QWidget*>()) {
    auto* section = dynamic_cast<CollapsibleAttributeSection*>(widget);
    if (section && section->sectionKey() == QStringLiteral("Coordinates")) {
      coordinates = section;
      break;
    }
  }
  if (!coordinates) {
    std::fprintf(stderr, "attribute tabs: no Coordinates section\n");
    return false;
  }
  attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->transform_attributes());
  QApplication::processEvents();
  coordinates->setExpanded(false);
  passed &= check(editor_.session.set_selection(group).ok, "select group for sections");
  sync_panels();
  attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->transform_attributes());
  QApplication::processEvents();
  passed &= check(coordinates->expanded(), "group Coordinates expanded");
  passed &= check(editor_.session.set_selection(rectangle).ok, "select rectangle for sections");
  sync_panels();
  passed &= check(attributes_panel_->tabs()->currentWidget() ==
                      attributes_panel_->transform_attributes(),
                  "rectangle returns to Transform");
  passed &= check(!coordinates->expanded(), "rectangle Coordinates stay collapsed");

  if (!passed) {
    std::fprintf(stderr,
        "attribute tabs pre-aggregate contract failed: [%s] rectangle=[%s] group=[%s]\n",
        qPrintable(failed_steps.join(QStringLiteral("; "))),
        qPrintable(rectangle_tabs.join(QStringLiteral(" | "))),
        qPrintable(group_tabs.join(QStringLiteral(" | "))));
  }
  const bool pre_aggregate_passed = passed;
  const auto select_first = editor_.session.set_selection(rectangle);
  const auto prepare_first = editor_.properties.set_properties({
      {std::string(vecto::core::kTransformPositionX), 0.0},
      {std::string(vecto::core::kBaseFillColor),
       vecto::core::Color{76, 141, 255, 255}}}, "Prepare Mixed Attributes");
  const auto create_second = editor_.creation.create_rectangle();
  const auto second = editor_.session.selection().primary.value_or(vecto::core::Uuid{});
  const auto prepare_second = editor_.properties.set_properties({
      {std::string(vecto::core::kTransformPositionX), 75.0},
      {std::string(vecto::core::kBaseFillColor),
       vecto::core::Color{232, 93, 74, 255}}}, "Prepare Mixed Attributes");
  const auto prepare_name = editor_.hierarchy.rename_selection("Other Name");
  vecto::core::LockScopes mixed_lock;
  mixed_lock.set(vecto::core::LockScope::hierarchy, true);
  const auto prepare_lock = editor_.hierarchy.set_selection_locks(mixed_lock);
  const auto select_both = editor_.session.set_selection({rectangle, second}, second);
  const bool mixed_setup_ok = select_first.ok && prepare_first.ok && create_second.ok &&
      prepare_second.ok && prepare_name.ok && prepare_lock.ok && select_both.ok;
  passed &= mixed_setup_ok;
  if (!mixed_setup_ok) {
    std::fprintf(stderr, "mixed setup actions: select='%s' first='%s' create='%s' "
        "second='%s' name='%s' lock='%s' both='%s'\n", select_first.message.c_str(),
        prepare_first.message.c_str(), create_second.message.c_str(),
        prepare_second.message.c_str(), prepare_name.message.c_str(),
        prepare_lock.message.c_str(), select_both.message.c_str());
  }
  sync_panels();
  if (!mixed_setup_ok) std::fprintf(stderr, "mixed attribute setup failed\n");

  // Inspector pages refresh lazily: AttributesPanel::refresh_panel() only
  // refreshes the current page and marks the rest dirty. The Transform page
  // is current here; the Name field and lock checks live on the Basic page
  // (Slice001Controls), which is shown before they are checked below.
  auto* position_field = findChild<QDoubleSpinBox*>(
      QStringLiteral("transform.position.x"));
  const auto section_headers = findChildren<QToolButton*>(
      QStringLiteral("attributeSectionHeader"));
  const bool canonical_chevrons = !section_headers.empty() &&
      std::ranges::all_of(section_headers, [](const QToolButton* header) {
        return header->arrowType() == Qt::NoArrow && !header->icon().isNull();
      });
  const bool responsive_scrub = std::abs(
      vecto::ui::ScrubbableDoubleSpinBox::linearScrubValue(
          0.0, 10.0, Qt::NoModifier, 1.0) - 10.0) < 1e-9;
  const bool numeric_mixed = position_field &&
      position_field->property("vectoMixed").toBool();
  const bool numeric_marker = position_field &&
      position_field->specialValueText() == QStringLiteral("—");
  const bool color_mixed = quick_fields_->fill()->property("vectoMixedColor").toBool();
  const bool no_legacy_controls =
      findChild<QLineEdit*>(QStringLiteral("relativeTransformX")) == nullptr &&
      std::ranges::none_of(findChildren<QPushButton*>(), [](const QPushButton* button) {
        return button->text().contains(QStringLiteral("Relative X")) ||
            button->text().contains(QStringLiteral("Children Independently"));
      }) &&
      std::ranges::none_of(attributes_panel_->tabs()->findChildren<QWidget*>(),
          [](const QWidget* widget) {
            const auto* section = dynamic_cast<const CollapsibleAttributeSection*>(widget);
            return section && section->sectionKey() == QStringLiteral("Multi-Edit");
          });

  if (position_field) {
    position_field->setValue(42.0);
    QMetaObject::invokeMethod(position_field, "editingFinished");
    QApplication::processEvents();
    const auto* first_rectangle = editor_.session.document().find_primitive(rectangle);
    const auto* second_rectangle = editor_.session.document().find_primitive(second);
    const bool numeric_apply = first_rectangle && second_rectangle &&
        first_rectangle->transform.position.x == 42.0 &&
        second_rectangle->transform.position.x == 42.0;
    passed &= numeric_apply;
    if (!numeric_apply) std::fprintf(stderr, "aggregate numeric apply failed: %.3f %.3f\n",
        first_rectangle ? first_rectangle->transform.position.x : -999.0,
        second_rectangle ? second_rectangle->transform.position.x : -999.0);
  }

  attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->slice001_controls());
  QApplication::processEvents();
  sync_panels();
  auto* name_field = findChild<QLineEdit*>(QStringLiteral("attributeName"));
  auto* enabled_field = findChild<QCheckBox*>(QStringLiteral("attributeHierarchyLock"));
  const bool basic_current =
      attributes_panel_->tabs()->currentWidget() == attributes_panel_->slice001_controls();
  const bool name_empty = name_field && name_field->text().isEmpty();
  const bool name_marker = name_field && name_field->placeholderText() == QStringLiteral("—");
  const bool enabled_mixed = enabled_field &&
      enabled_field->checkState() == Qt::PartiallyChecked;
  const bool mixed_contract_ok = position_field && name_field && enabled_field &&
      numeric_mixed && numeric_marker && name_empty && name_marker && enabled_mixed &&
      color_mixed && canonical_chevrons && responsive_scrub && no_legacy_controls;
  passed &= mixed_contract_ok;
  if (!mixed_contract_ok) {
    std::fprintf(stderr,
        "mixed attribute contract failed: position=%d numeric_mixed=%d marker=%d "
        "basic_current=%d name=%d name_empty=%d name_marker=%d (text='%s' placeholder='%s') "
        "enabled=%d enabled_mixed=%d (state=%d) color_mixed=%d chevrons=%d scrub=%d "
        "no_legacy=%d\n",
        position_field != nullptr, numeric_mixed, numeric_marker, basic_current,
        name_field != nullptr, name_empty, name_marker,
        name_field ? qPrintable(name_field->text()) : "",
        name_field ? qPrintable(name_field->placeholderText()) : "",
        enabled_field != nullptr, enabled_mixed,
        enabled_field ? static_cast<int>(enabled_field->checkState()) : -1,
        color_mixed, canonical_chevrons, responsive_scrub, no_legacy_controls);
  }

  if (name_field) {
    // Slice001Controls::rename() commits on editingFinished only when the
    // field is modified and its targets match the current selection (set by
    // the Basic page refresh above); setText() alone clears the modified flag.
    name_field->setText(QStringLiteral("Shared Name"));
    name_field->setModified(true);
    QMetaObject::invokeMethod(name_field, "editingFinished");
    QApplication::processEvents();
    const bool text_apply = editor_.session.document().name_of(rectangle) == "Shared Name" &&
        editor_.session.document().name_of(second) == "Shared Name";
    passed &= text_apply;
    if (!text_apply) std::fprintf(stderr,
        "aggregate text apply failed: '%s' '%s' (field='%s' modified=%d enabled=%d)\n",
        std::string(editor_.session.document().name_of(rectangle)).c_str(),
        std::string(editor_.session.document().name_of(second)).c_str(),
        qPrintable(name_field->text()), name_field->isModified(), name_field->isEnabled());
  }
  if (enabled_field) {
    enabled_field->click();
    QApplication::processEvents();
    const bool lock_apply = editor_.session.document().locks_of(rectangle)->contains(
        vecto::core::LockScope::hierarchy) &&
        editor_.session.document().locks_of(second)->contains(
            vecto::core::LockScope::hierarchy);
    passed &= lock_apply;
    if (!lock_apply) std::fprintf(stderr, "aggregate lock apply failed: state=%d\n",
        static_cast<int>(enabled_field->checkState()));
  }
  // The lock click above hierarchy-locks both rectangles, and a hierarchy
  // lock refuses appearance edits (AppearanceFamily::set_appearance_properties).
  // Unlock them so the shared color edit exercises the mixed-color reset.
  const auto unlock_both = editor_.hierarchy.set_selection_lock(
      vecto::core::LockScope::hierarchy, false);
  const auto shared_color = vecto::core::Color{53, 185, 200, 255};
  const auto shared_color_edit = editor_.properties.set_properties({
      {std::string(vecto::core::kBaseFillColor), shared_color}},
      "Set Shared Color");
  sync_panels();
  const auto* first_colored = editor_.session.document().find_primitive(rectangle);
  const auto* second_colored = editor_.session.document().find_primitive(second);
  const bool shared_color_ok = unlock_both.ok && shared_color_edit.ok &&
      first_colored && second_colored &&
      vecto::core::base_paint(editor_.session.document(), rectangle).fill.color == shared_color &&
      vecto::core::base_paint(editor_.session.document(), second).fill.color == shared_color &&
      !quick_fields_->fill()->property("vectoMixedColor").toBool();
  passed &= shared_color_ok;
  if (!shared_color_ok) {
    std::fprintf(stderr,
        "aggregate shared color failed: unlock='%s' edit='%s' mixed_marker=%d\n",
        unlock_both.message.c_str(), shared_color_edit.message.c_str(),
        quick_fields_->fill()->property("vectoMixedColor").toBool());
  }

  // Two rectangles share a Fields tab (primitive parameter sockets); only
  // Effectors stay absent for primitives.
  const QStringList mixed_tabs = labels();
  const bool final_controls = name_field != nullptr &&
      findChild<QComboBox*>(QStringLiteral("attributeVisibility")) != nullptr &&
      findChild<QCheckBox*>(QStringLiteral("attributeSelectionLock")) != nullptr &&
      position_field != nullptr && section_headers.size() >= 3 &&
      !mixed_tabs.contains(QStringLiteral("Effectors"));
  if (!final_controls) {
    std::fprintf(stderr, "attribute tabs final controls failed: headers=%lld tabs=[%s]\n",
        static_cast<long long>(section_headers.size()),
        qPrintable(mixed_tabs.join(QStringLiteral(" | "))));
  }
  passed &= final_controls;
  const bool extrude_passed = exercise_extrude_appearance_contract();
  passed &= extrude_passed;
  if (!passed) {
    std::fprintf(stderr,
        "attribute tabs aggregate contract failed: pre_aggregate=%d mixed_setup=%d "
        "mixed_contract=%d final_controls=%d extrude=%d\n",
        pre_aggregate_passed, mixed_setup_ok, mixed_contract_ok, final_controls,
        extrude_passed);
  }
  return passed;
}

}  // namespace vecto_desktop

#endif  // _WIN32
