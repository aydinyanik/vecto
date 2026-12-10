  {
    const auto saved_hotkeys = hotkeys().presets();
    auto remapped = hotkeys().bindings();
    remapped["NodeTool"] = {Qt::Key_F8, {}, HotkeyTrigger::key};
    remapped["CanvasPan"] = {Qt::Key_Space, {}, HotkeyTrigger::left_drag};
    remapped["timelinePlay"] = {};
    remapped["CameraLook"] = {0, {}, HotkeyTrigger::right_drag};
    remapped["CameraForward"] = {Qt::Key_F9, {}, HotkeyTrigger::key};
    remapped["FrameSelected"] = {Qt::Key_F7, {}, HotkeyTrigger::key};
    const auto apply_error = hotkeys().apply(remapped);
    const bool applied = apply_error.isEmpty();
    auto* frame_action = findChild<QAction*>(QStringLiteral("FrameSelected"));
    const bool menu_rebound = frame_action && frame_action->shortcut() == QKeySequence(Qt::Key_F7);
    canvas_->activate_move_tool(false); object_manager_->tree()->setFocus();
    key(object_manager_->tree(), Qt::Key_A);
    const bool old_key_removed = !canvas_->node_tool_active();
    key(object_manager_->tree(), Qt::Key_F8);
    const bool node_rebound = canvas_->node_tool_active();
    canvas_->setFocus();
    const auto unpanned_custom = canvas_->view_point_for_world(anchor);
    QKeyEvent pan_hold(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QKeyEvent pan_release(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &pan_hold);
    drag(Qt::LeftButton, {24, 15});
    QApplication::sendEvent(canvas_, &pan_release);
    const bool pan_rebound = canvas_->view_point_for_world(anchor) != unpanned_custom;
    orbit->trigger();
    const auto before_custom_orbit = editor_.frame.editor_camera() ?
        std::make_optional(*editor_.frame.editor_camera()) : std::nullopt;
    drag(Qt::RightButton, {28, -12});
    const auto after_custom_orbit = editor_.frame.editor_camera() ?
        std::make_optional(*editor_.frame.editor_camera()) : std::nullopt;
    const bool orbit_rebound = after_custom_orbit && (!before_custom_orbit ||
        before_custom_orbit->camera.world_to_view.m != after_custom_orbit->camera.world_to_view.m);
    fly->trigger();
    QKeyEvent fly_hold(QEvent::KeyPress, Qt::Key_F9, Qt::NoModifier);
    QKeyEvent fly_release(QEvent::KeyRelease, Qt::Key_F9, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &fly_hold);
    QEventLoop custom_flight; QTimer::singleShot(80, &custom_flight, &QEventLoop::quit); custom_flight.exec();
    QApplication::sendEvent(canvas_, &fly_release);
    const auto after_custom_flight = editor_.frame.editor_camera();
    const bool flight_rebound = after_custom_orbit && after_custom_flight &&
        after_custom_orbit->camera.world_to_view.m != after_custom_flight->camera.world_to_view.m;
    key(canvas_, Qt::Key_Escape);
    canvas_->activate_move_tool(false);
    const bool restored = hotkeys().apply_presets(saved_hotkeys).isEmpty();
    require(restored, "restore original hotkeys after remapping checks");
    require(applied, qPrintable(QStringLiteral("apply real desktop catalog: ") + apply_error));
    require(menu_rebound, "menu shortcuts update immediately");
    require(old_key_removed && node_rebound, "remapped tool shortcut replaces the old key across panels");
    require(pan_rebound, "held-key canvas pan uses the remapped mouse button");
    require(orbit_rebound, "3D orbit uses the remapped mouse button");
    require(flight_rebound, "3D flight uses the remapped key");
    require(DocumentCodec::encode(editor_.session.document()) == base, "navigation hotkeys preserve artwork");
  }
