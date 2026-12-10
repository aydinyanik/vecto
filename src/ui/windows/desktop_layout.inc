void VectoWindow::apply_layout() {
  if (application_menus_->animation_mode_action()) {
    const QSignalBlocker blocker(application_menus_->animation_mode_action());
    application_menus_->animation_mode_action()->setChecked(workspace_.animation_mode);
  }
  const auto screen_size = screen() ? screen()->geometry().size() : QSize{};
  const bool ultrawide = screen_size.height() > 0 &&
      static_cast<double>(screen_size.width()) / screen_size.height() >= 21.0 / 9.0;
  const bool full_height = QSettings().value(
      QStringLiteral("view/fullHeightRightPanel"), ultrawide).toBool();
  if (auto* action = application_menus_->full_height_action()) {  // no whole-window search per refresh
    const QSignalBlocker blocker(action);
    action->setChecked(full_height);
  }
  // The status bar is a shell surface too: keep the 4 px gutter below it.
  constexpr int kStatusGutter = 4;
  auto layout = vecto::application::evaluate_layout(width(), height() - kStatusGutter, workspace_);
  const bool bottom_panel_visible = layout.timeline.height > 0;
  const int timeline_gutter = bottom_panel_visible ? 4 : 0;
  layout.timeline.y -= timeline_gutter;
  layout.right_dock.height -= timeline_gutter;
  const bool collapsed = layout.forced_right_collapse || workspace_.right_dock_collapsed;
  workspace_docks_->setRightCollapsed(collapsed);
  if (full_height) layout.right_dock.height += layout.timeline.height + timeline_gutter;
  // Four-pixel gutters separate the rounded shell surfaces without overlapping
  // the native canvas or reducing any authored control's height. The header
  // keeps the same gutter above it as on its sides.
  constexpr int kShellTop = vecto_desktop::HeaderBar::top_gutter + vecto_desktop::HeaderBar::height + 4;
  const int docks_height = std::max(0, layout.right_dock.height - 8 - vecto_desktop::HeaderBar::top_gutter);
  workspace_docks_->setGeometry(4, kShellTop, width() - 8 - (collapsed ? 44 : 0), docks_height);
  workspace_docks_->layout()->activate();
  const auto viewport = workspace_docks_->centralWidget()->rect();
  // The quick fields keep their authored height above the canvas; the actions bar
  // sits below it, each separated by a four-pixel gutter. Both stay raster widgets
  // outside the native canvas. The tool rail is a dock beside the viewport.
  // Both bars inset their controls 8 px on every side: 48 px quick fields, 28 px actions.
  constexpr int kQuickFieldsHeight = 64, kActionsBarHeight = 44, kGutter = 4;
  layout.context_toolbar = {0, 0, viewport.width(), kQuickFieldsHeight};
  const int canvas_y = kQuickFieldsHeight + kGutter;
  layout.canvas = {0, canvas_y, viewport.width(),
      std::max(0, viewport.height() - canvas_y - kGutter - kActionsBarHeight -
                      (full_height ? layout.timeline.height + timeline_gutter : 0))};
  layout.search.x -= vecto::ui::windows::WindowHeader::controls_width + 4;
  layout.title.x -= 4;
  header_->apply_layout(width(), QRect(layout.title.x, layout.title.y, layout.title.width, layout.title.height),
                        QRect(layout.search.x, layout.search.y, layout.search.width, layout.search.height));
  context_->setGeometry(layout.context_toolbar.x, layout.context_toolbar.y,
                        layout.context_toolbar.width, layout.context_toolbar.height);
  context_->place_actions(QRect(0, layout.canvas.y + layout.canvas.height + kGutter,
                                viewport.width(), kActionsBarHeight));
  const bool pencil_context = canvas_->pencil_tool_active() && !canvas_->knife_tool_active() &&
      !canvas_->blob_brush_tool_active() && !canvas_->twirl_tool_active();
  const bool text_context = !pencil_context && editor_.session.selection().primary &&
      editor_.session.document().find_text(*editor_.session.selection().primary);
  context_->place_text_bar();
  shape_builder_context_->place(context_->width());
  const int appearance_x = 8;
  const int properties_x = quick_fields_->place(context_->width(), pencil_context, text_context);
  if (pencil_context_) {
    const int pencil_x = pencil_context ? properties_x : appearance_x;
    pencil_context_->setGeometry(pencil_x, 4,
        std::max(0, std::min(1020, context_->width() - pencil_x - 8)), 56);
  }
  // The docked Bone Weights bar fills the upper row: the rig buttons follow the actions
  // bar's Shape/Handles switch, where it has room for them.
  const bool weights_docked = paint_field_context_ && !paint_field_context_->isHidden() &&
      paint_field_context_->parentWidget() == context_;
  rig_setup_button_->place(context_->width(), context_->actions_bar(),
      weights_docked ? std::optional{canvas_->canvas_mode_control()->sizeHint().width() + 20} : std::nullopt);
  if (pixel_selection_context_) pixel_selection_context_->setGeometry(4, 2, std::max(0, context_->width()-8), 60);
  if (fill_context_) fill_context_->setGeometry(4, 2, std::max(0, context_->width()-8), 60);
  if (color_mixer_) color_mixer_->place(8);
  if (brush_shelf_ && color_mixer_) {
    const int shelf_x = color_mixer_->geometry().right() + 17;
    brush_shelf_->setGeometry(shelf_x, 8, std::max(0, context_->width() - shelf_x - 8), 48);
  }
  if (field_quick_context_) field_quick_context_->setGeometry(4, 2, std::max(0, context_->width()-8), 60);
  if (splat_mesh_context_) splat_mesh_context_->setGeometry(8, 8, splat_mesh_context_->sizeHint().width(), 48);
  dock_chrome_->place_workspace_buttons(width());
  // Outside Animation Mode the collapsed bottom panel has no strip of its own:
  // its expand toggle sits at the foot of the tool rail. Once open, the panel
  // carries the toggle, since the shortened rail may no longer show its foot.
  tool_rail_->sync_bottom_panel_toggle(!workspace_.animation_mode && !bottom_panel_visible);
  tool_rail_->layout_tools();
  // Creation menus open downward once nothing docked sits above the toolbar.
  const bool create_downward = workspace_docks_->dockedAtTop(workspace_docks_->panel(QStringLiteral("create")));
  creation_bar_->set_popup_downward(create_downward);
  canvas_->setGeometry(layout.canvas.x, layout.canvas.y, layout.canvas.width, layout.canvas.height);
  // Refresh sets contextual visibility before layout. Hidden tools need no size
  // hints, and visible ones need only their final geometry (not adjustSize first).
  if (paint_field_context_ && !paint_field_context_->isHidden()) {
    if (paint_field_context_->parentWidget() == context_) {
      // Centered in the upper toolbar row.
      paint_field_context_->setGeometry(4, 13, std::max(0, context_->width() - 8), 38);
    } else {
      paint_field_context_->setGeometry(12, 12, std::min(std::max(360, paint_field_context_->sizeHint().width()),
                                                         std::max(220, layout.canvas.width - 24)), 38);
    }
    paint_field_context_->raise();
  }
  if (!point_cloud_context_->isHidden()) {
    point_cloud_context_->setGeometry(
        12, 12, std::min(std::max(360, point_cloud_context_->sizeHint().width()),
                         std::max(220, layout.canvas.width - 24)), 38);
    point_cloud_context_->raise();
  }
  if (!artistic_text_context_->isHidden()) {
    artistic_text_context_->setGeometry(
        12, 12,
        std::min(std::max(480, artistic_text_context_->sizeHint().width()),
                 std::max(220, layout.canvas.width - 24)), 38);
    artistic_text_context_->raise();
  }
  if (!gradient_context_->isHidden()) {
    gradient_context_->setGeometry(
        12, 12, std::min(std::max(220, gradient_context_->sizeHint().width()),
                         std::max(220, layout.canvas.width - 24)), 38);
    gradient_context_->raise();
  }
  if (mask_quick_context_ && !mask_quick_context_->isHidden()) {
    mask_quick_context_->setGeometry(12, 12, std::min(std::max(520, mask_quick_context_->sizeHint().width()),
                                                      std::max(220, layout.canvas.width - 24)), 38);
    mask_quick_context_->raise();
  }
  if (pen_point_context_ && !pen_point_context_->isHidden()) {
    pen_point_context_->setGeometry(12, 12, std::min(pen_point_context_->sizeHint().width(),
                                                     std::max(220, layout.canvas.width - 24)), 38);
    pen_point_context_->raise();
  }
  if (pencil_cleanup_context_ && !pencil_cleanup_context_->isHidden()) {
    pencil_cleanup_context_->setGeometry(
        12, 12,
        std::min(std::max(300, pencil_cleanup_context_->sizeHint().width()),
                 std::max(220, layout.canvas.width - 24)), 38);
    pencil_cleanup_context_->raise();
  }
  const auto right_bounds = workspace_docks_->rightPanelBounds();
  dock_chrome_->place_right_dock(width(), kShellTop, docks_height, collapsed,
                                 collapsed || (!right_bounds.isEmpty() && workspace_docks_->rightHeaderHasSpace(44)));
  if (full_height) {
    // Follow the actual dock splitter, including hidden/floating panels, rather
    // than the legacy saved dock width. Keep the collapsed rail unobscured. A panel
    // docked beside the canvas that ends above the bottom panel (3D Preview) is
    // not part of the full-height column: the bottom panel runs below it.
    const auto column = workspace_docks_->rightPanelBounds(true);
    layout.timeline.width = collapsed ? width() - 44
        : column.isEmpty() ? width() : workspace_docks_->x() + column.left();
  }
  // The full-height dock host also extends its left rail behind the timeline.
  // Clip that covered area and its top gutter, retaining the full right panels.
  int rail_covered = 0;
  if (full_height && bottom_panel_visible) {
    const int bottom = layout.timeline.y - 4 - workspace_docks_->y();
    const int covered_right = layout.timeline.width - workspace_docks_->x();
    workspace_docks_->setCoveredBottom(QRect(0, bottom, covered_right, workspace_docks_->height() - bottom));
    // Bottom-pinned rail tools (Isolate) must stay above the clipped strip.
    if (tool_rail_->window() == window()) {
      const QPoint rail_origin = tool_rail_->mapTo(workspace_docks_, QPoint{});
      if (rail_origin.x() < covered_right)
        rail_covered = rail_origin.y() + tool_rail_->height() - bottom;
    }
  } else {
    workspace_docks_->setCoveredBottom({});
  }
  tool_rail_->set_covered_bottom(rail_covered);
  timeline_->raise();
  timeline_->apply_layout(QRect(layout.timeline.x + 4, layout.timeline.y, layout.timeline.width - 8,
                                layout.timeline.height), layout.forced_timeline_collapse);
  status_bar_->setGeometry(layout.status.x + kStatusGutter, layout.status.y,
                           layout.status.width - 2 * kStatusGutter, layout.status.height);
  // Dock splitters are raised during layout. Keep the anchored search surface
  // above every sibling so handles can never cut through its rounded panel.
  if (command_palette_->popup() && command_palette_->popup()->isVisible()) {
    command_palette_->popup()->reposition();
    command_palette_->popup()->raise();
  }
}

// Rail tools are authored in vertical rail coordinates (kept in "railGeometry");
// a rail docked above the quick toolbar or the timeline transposes them.
