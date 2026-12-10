#include "desktop_harness_window.hpp"
#include <QtGui/QHelpEvent>
#include <QtWidgets/QToolTip>

namespace vecto_desktop {

bool DesktopHarnessWindow::run_curve_shape_animation_smoke() {
  using namespace vecto::core;
  smoke_ = true;
  bool passed = true;
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "Curve Shape animation: %s\n", label); }
    return ok;
  };
  const auto wait = [](int ms) {
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < ms) { QApplication::processEvents(); QThread::msleep(1); }
  };
  const auto mouse = [&](QEvent::Type type, QPointF point, Qt::MouseButton button = Qt::LeftButton) {
    QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
        type == QEvent::MouseMove ? Qt::NoButton : button,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : button, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &event);
  };
  if (!check(editor_.session.new_document().ok && editor_.creation.create_circle().ok &&
      editor_.paths.convert_selection_to_curves().ok, "fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto base = *editor_.session.document().find_path(owner);
  const auto initial = editor_.session.document(); const auto initial_history = editor_.session.undo_size();
  editor_.timeline.set_default_interpolation(AnimationInterpolation::linear);
  canvas_->activate_move_tool(); editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
  editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape);
  resize(1920, 1080); raise(); activateWindow(); sync_panels(); canvas_->fit_canvas(); wait(150);
  const auto position = [&] { return canvas_->selection_overlay().selection_quad()[2]; };
  const auto menu_command = [&](bool reset, QString expected_state) {
    bool activated = false;
    QTimer poll; poll.setInterval(5); QElapsedTimer elapsed; elapsed.start();
    connect(&poll, &QTimer::timeout, this, [&] {
      auto* menu = findChild<QMenu*>(QStringLiteral("curveShapeMenu"));
      if (elapsed.elapsed() > 5000) { poll.stop(); if (menu) menu->close(); return; }
      if (!menu || !menu->isVisible()) return;
      auto* status = menu->findChild<QLabel*>(QStringLiteral("curveShapeAnimationState"));
      check(status && status->property("animationState").toString() == expected_state,
          "resize context displays authored-field animation feedback");
      auto* target = reset ? menu : menu->findChild<QMenu*>(QStringLiteral("pathPointAnimationMenu"));
      auto* action = menu->findChild<QAction*>(reset ? QStringLiteral("curveShapeReset") : QStringLiteral("pathPointSetKey"));
      if (!check(target && action && action->isEnabled(), "resize key/restore action is eligible")) {
        poll.stop(); menu->close(); return;
      }
      if (!target->isVisible()) {
        menu->setActiveAction(target->menuAction());
        for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
          QKeyEvent right(type, Qt::Key_Right, Qt::NoModifier); QApplication::sendEvent(menu, &right);
        }
        return;
      }
      connect(action, &QAction::triggered, &poll, [&] { activated = true; poll.stop(); });
      target->setActiveAction(action);
      for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent enter(type, Qt::Key_Return, Qt::NoModifier); QApplication::sendEvent(target, &enter);
      }
      // Finish popup focus restoration before running the queued authored command.
      for (auto* popup : {target, menu}) {
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier); QApplication::sendEvent(popup, &escape);
      }
    });
    poll.start(); const auto at = position();
    mouse(QEvent::MouseButtonPress, at, Qt::RightButton); mouse(QEvent::MouseButtonRelease, at, Qt::RightButton);
    while (poll.isActive()) { QApplication::processEvents(); QThread::msleep(1); }
    QApplication::processEvents(); canvas_->clearFocus(); QApplication::processEvents();
    return check(activated, "native resize context command activates");
  };
  if (!menu_command(false, "not animated")) return false;
  check(editor_.session.document().base_animation_tracks().size() == 28, "shape context keys stable points, vectors and pivot compensation");
  check(editor_.timeline.set_current_frame(10).ok, "resize frame"); sync_panels();
  const auto drag = [&](bool cancel) {
    const auto from = position(), to = from + QPointF(50, 35);
    mouse(QEvent::MouseButtonPress, from, Qt::LeftButton);
    for (int i = 1; i <= 8; ++i) mouse(QEvent::MouseMove, from + (to - from) * (i / 8.0), Qt::LeftButton);
    wait(40);
    check(editor_.session.transaction_active(), "production Shape handle previews a resize");
    if (cancel) {
      QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier); QApplication::sendEvent(canvas_, &escape);
    }
    mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton); wait(40);
    check(!editor_.session.transaction_active(), "production Shape handle finishes its transaction");
  };
  const auto keyed = editor_.session.document(); const auto history = editor_.session.undo_size();
  drag(true); check(editor_.session.document() == keyed && editor_.session.undo_size() == history, "Escape restores Curve geometry and keys");
  drag(false);
  const auto resized = editor_.session.document();
  const auto final_pose = *editor_.session.displayed_document().find_path(owner);
  check(*resized.find_path(owner) == base && final_pose.contours != base.contours && editor_.session.undo_size() == history + 1,
      "ordinary resize edits active tracks in one history entry without baking base geometry");
  check(editor_.session.undo().ok && editor_.session.document() == keyed && editor_.session.redo().ok && editor_.session.document() == resized,
      "native Shape resize has exact undo/redo");
  check(editor_.timeline.set_current_frame(5).ok, "sample between resized poses"); sync_panels();
  const auto sampled_pose = *editor_.session.displayed_document().find_path(owner);
  check(sampled_pose.contours != base.contours && sampled_pose.contours != final_pose.contours &&
      editor_.session.document() == resized, "scrubbing updates displayed shape without authoring intent");
  drag(false);
  check(*editor_.session.document().find_path(owner) == base && editor_.session.undo().ok && editor_.session.document() == resized,
      "native resize from interpolated points preserves source companions");
  sync_panels();
  if (!menu_command(false, "animated; no key on current frame")) return false;
  const auto keyed_midpoint = editor_.session.document();
  if (!menu_command(true, "key on current frame")) return false;
  check(editor_.session.displayed_document().find_path(owner)->contours == base.contours &&
      *editor_.session.document().find_path(owner) == base, "context restore keys authored point pose");
  check(editor_.session.undo().ok && editor_.session.document() == keyed_midpoint, "context restore is independently undoable");
  const auto x = path_point_animation_property(base.contours[0].anchors[0].id, "position.x");
  const auto track = *editor_.session.document().find_base_animation_track(owner, x);
  check(editor_.timeline.set_animation_track_enabled(track.id, false).ok && editor_.timeline.set_auto_key(true).ok, "disabled track fixture");
  sync_panels(); drag(false);
  check(editor_.session.document().find_base_animation_track(track.id)->keys == track.keys &&
      editor_.session.document().find_path(owner)->contours[0].anchors[0].position.x != base.contours[0].anchors[0].position.x,
      "native resize edits disabled channel base with Auto Key on");
  while (editor_.session.undo_size() > initial_history)
    if (!check(editor_.session.undo().ok, "restore fixture history")) return false;
  check(editor_.session.document() == initial, "restore untracked authored Curve"); sync_panels();
  drag(false);
  check(editor_.session.document().find_base_animation_track(owner, x) && *editor_.session.document().find_path(owner) == base &&
      !editor_.session.document().find_base_animation_track(owner, kTransformScaleX),
      "native Curve Shape resize Auto Keys points rather than object scale");
  if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.paths.convert_selection_to_curves().ok && editor_.timeline.set_auto_key(false).ok &&
      editor_.timeline.set_current_frame(0).ok, "pending corner menu fixture")) return false;
  const auto corner_owner = *editor_.session.selection().primary;
  const auto corner_base = *editor_.session.document().find_path(corner_owner);
  const auto& contour = corner_base.contours[0]; const auto& anchor = contour.anchors[0];
  canvas_->activate_corner_tool();
  check(editor_.paths.select_path_component(PathComponentRef{corner_owner, contour.id, anchor.id, PathComponent::anchor}).ok &&
      editor_.timeline.component_animation_command(editor_.paths.path_point_animation_addresses(true), ComponentKeyCommand::set).ok &&
      editor_.timeline.set_current_frame(10).ok, "key selected corner radius");
  sync_panels(); canvas_->fit_canvas(); wait(80);
  auto* radius = canvas_->findChild<QDoubleSpinBox*>(QStringLiteral("canvasParameter0"));
  if (!check(radius && radius->isVisible(), "production Corner numeric field")) return false;
  const auto corner_before = editor_.session.document(); const auto corner_history = editor_.session.undo_size();
  radius->setFocus(); wait(10);
  QKeyEvent edit(QEvent::KeyPress, Qt::Key_F2, Qt::NoModifier); QApplication::sendEvent(radius, &edit);
  auto* text = radius->findChild<QLineEdit*>();
  if (!check(text && radius->hasFocus(), "pending radius input owns focus")) return false;
  text->setText(QStringLiteral("20"));
  bool removed = false;
  QTimer poll; poll.setInterval(5); QElapsedTimer elapsed; elapsed.start();
  connect(&poll, &QTimer::timeout, this, [&] {
    const auto menus = findChildren<QMenu*>();
    for (auto* menu : menus) if (menu->isVisible()) {
      for (auto* action : menu->actions()) if (action->text() == QStringLiteral("Remove live corner")) {
        connect(action, &QAction::triggered, &poll, [&] { removed = true; poll.stop(); });
        menu->setActiveAction(action);
        for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
          QKeyEvent enter(type, Qt::Key_Return, Qt::NoModifier); QApplication::sendEvent(menu, &enter);
        }
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier); QApplication::sendEvent(menu, &escape);
        return;
      }
    }
    if (elapsed.elapsed() > 2000) {
      poll.stop();
      for (auto* menu : menus) if (menu->isVisible()) menu->close();
      check(false, "native corner context exposes Remove live corner");
    }
  });
  const auto world = editor_.session.displayed_document().world_matrix(corner_owner);
  const auto at = canvas_->view_point_for_world(transform_point(*world, anchor.position));
  poll.start(); mouse(QEvent::MouseButtonPress, at, Qt::RightButton); mouse(QEvent::MouseButtonRelease, at, Qt::RightButton);
  while (poll.isActive()) { QApplication::processEvents(); QThread::msleep(1); }
  QApplication::processEvents();
  const auto corner_property = path_point_animation_property(anchor.id, "corner_radius");
  const auto* corner_track = editor_.session.document().find_base_animation_track(corner_owner, corner_property);
  check(removed && !editor_.session.transaction_active() && corner_track && corner_track->keys.size() == 2 &&
      std::get<double>(corner_track->keys.back().value) == 0.0 &&
      *editor_.session.document().find_path(corner_owner) == corner_base && editor_.session.undo_size() == corner_history + 2,
      "Corner reset commits pending input then keys zero as a separate authored command");
  check(editor_.session.undo().ok && editor_.session.displayed_document().find_path(corner_owner)->contours[0].anchors[0].corner_radius == 20.0 &&
      editor_.session.undo().ok && editor_.session.document() == corner_before,
      "Corner pending input and context reset retain exact independent undo");
  const auto key = [&](int code) {
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &press);
    QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &release);
    QApplication::processEvents();
  };
  // One shared layout in either widget mode, then both sticky gestures.
  check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok &&
        editor_.creation.create_rectangle().ok, "shared resize fixture");
  const auto shared_rectangle = *editor_.session.selection().primary;
  check(editor_.creation.create_star(CreationMode::sibling).ok && editor_.properties.set_properties({
      {std::string(kTransformPositionX), 620.0}, {std::string(kTransformRotation), 23.0}}).ok,
      "shared radial fixture");
  const auto shared_star = *editor_.session.selection().primary;
  check(editor_.session.set_selection({shared_rectangle, shared_star}, shared_rectangle).ok,
        "shared selection");
  canvas_->activate_move_tool();
  for (const auto mode : {CanvasWidgetMode::transform_box, CanvasWidgetMode::parameter_widgets}) {
    editor_.tools.set_canvas_widget_mode(mode);
    editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape);
    sync_panels(); canvas_->fit_canvas(); canvas_->setFocus(); wait(80);
    const auto before = editor_.session.document();
    canvas_->enable_diagnostic_capture(true); canvas_->submit_scene();
    const auto frame = canvas_->consume_diagnostic_frame(); canvas_->enable_diagnostic_capture(false);
    check(frame.has_value(), "shared selection GPU capture");
    if (frame) {
      const QImage image(frame->bgra_pixels.data(), int(frame->width), int(frame->height),
                         int(frame->width * 4), QImage::Format_ARGB32);
      for (std::size_t i = 0; i < 8; ++i) {
        const auto geometry = canvas_->transform_handle_geometry(i);
        bool rendered = false;
        if (geometry) {
          const auto center = geometry->center() * canvas_->devicePixelRatioF();
          const int radius = int(7 * canvas_->devicePixelRatioF());
          for (int y = int(center.y()) - radius; y <= int(center.y()) + radius; ++y)
            for (int x = int(center.x()) - radius; x <= int(center.x()) + radius; ++x)
              if (image.rect().contains(x, y)) {
                const auto color = image.pixelColor(x, y);
                rendered |= color.red() > 170 && color.green() > 80 && color.green() < 180 && color.blue() < 110;
              }
        }
        check(rendered, "GPU renders each shared handle at its hit target");
      }
    }
    const auto handle = canvas_->transform_handle_geometry(4);
    check(handle.has_value(), "multiple primitive resize handles in Shape and Handles modes");
    if (handle) {
      const QPointF start = handle->center(), end = start + QPointF(75, -35);
      QCursor::setPos(canvas_->mapToGlobal(start.toPoint()));
      QMouseEvent hover(QEvent::MouseMove, start, canvas_->mapToGlobal(start.toPoint()), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &hover);
      QHelpEvent help(QEvent::ToolTip, start.toPoint(), canvas_->mapToGlobal(start.toPoint()));
      QApplication::sendEvent(canvas_, &help); wait(30);
      // Resize and rotate handles show no hover tooltip (owner request, see
      // ProductCanvas::update_handle_hover).
      if (QToolTip::isVisible() || !canvas_->toolTip().isEmpty())
        std::fprintf(stderr, "Shared hover visible=%d widget=%s shown=%s\n", QToolTip::isVisible(),
            qPrintable(canvas_->toolTip()), qPrintable(QToolTip::text()));
      check(!QToolTip::isVisible() && canvas_->toolTip().isEmpty(), "shared resize handle shows no hover tooltip");
      QToolTip::hideText();
      mouse(QEvent::MouseButtonPress, start);
      mouse(QEvent::MouseMove, end); QApplication::processEvents();
      mouse(QEvent::MouseButtonRelease, end); wait(40);
      check(editor_.session.document().find_primitive(shared_rectangle)->width > before.find_primitive(shared_rectangle)->width &&
            editor_.session.document().find_primitive(shared_star)->radius < before.find_primitive(shared_star)->radius &&
            editor_.session.document().transform_of(shared_star)->scale == before.transform_of(shared_star)->scale,
            "shared box stretches dimensions and contains constrained star");
      check(editor_.session.undo().ok && editor_.session.document() == before, "shared resize one undo");
    }
  }
  for (const auto resize_mode : {CanvasResizeMode::shape, CanvasResizeMode::transform}) {
    editor_.tools.set_canvas_resize_mode(resize_mode); sync_panels(); canvas_->setFocus(); wait(50);
    const auto before = editor_.session.document();
    const QPointF start(35, 40), end(85, 15);
    key(Qt::Key_S);
    mouse(QEvent::MouseButtonPress, start); mouse(QEvent::MouseMove, end);
    mouse(QEvent::MouseButtonRelease, end); wait(40);
    const auto* changed = editor_.session.document().find_primitive(shared_rectangle);
    check(resize_mode == CanvasResizeMode::shape
        ? changed->width > before.find_primitive(shared_rectangle)->width && changed->transform.scale == before.transform_of(shared_rectangle)->scale
        : changed->transform.scale.x > before.transform_of(shared_rectangle)->scale.x && changed->width == before.find_primitive(shared_rectangle)->width,
        "sticky S obeys active resize mode");
    key(Qt::Key_Escape);
    check(editor_.session.undo().ok && editor_.session.document() == before, "sticky S one undo");
    canvas_->setFocus(); key(Qt::Key_R);
    mouse(QEvent::MouseButtonPress, start); mouse(QEvent::MouseMove, end);
    mouse(QEvent::MouseButtonRelease, end); wait(40);
    check(std::abs(editor_.session.document().transform_of(shared_star)->rotation -
        before.transform_of(shared_star)->rotation - 37.5) < 1e-6, "sticky R adds to offset using both axes");
    key(Qt::Key_Escape);
    check(editor_.session.undo().ok && editor_.session.document() == before, "sticky R one undo");
    canvas_->setFocus(); key(Qt::Key_S);
    mouse(QEvent::MouseButtonPress, start); mouse(QEvent::MouseMove, end); QApplication::processEvents();
    key(Qt::Key_Escape); mouse(QEvent::MouseButtonRelease, end);
    check(editor_.session.document() == before && !editor_.session.transaction_active(), "sticky Escape restores layout");
  }
  check(editor_.paths.convert_selection_to_curves().ok, "convert shared selection to drawn Curves");
  editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape);
  for (const auto widget_mode : {CanvasWidgetMode::transform_box, CanvasWidgetMode::parameter_widgets}) {
    editor_.tools.set_canvas_widget_mode(widget_mode); sync_panels(); canvas_->fit_canvas(); wait(40);
    const auto before = editor_.session.document();
    const auto handle = canvas_->transform_handle_geometry(4);
    check(handle.has_value(), "drawn Curves expose shared resize handles");
    if (!handle) continue;
    const auto start = handle->center();
    const auto end = start + QPointF(50, 30);
    mouse(QEvent::MouseButtonPress, start); mouse(QEvent::MouseMove, end);
    mouse(QEvent::MouseButtonRelease, end); wait(40);
    for (const auto& id : editor_.session.selection().ordered) {
      const auto* path = editor_.session.document().find_path(id);
      check(path && path->contours != before.find_path(id)->contours &&
            path->transform.scale == before.transform_of(id)->scale, "shared drag resizes every Curve shape");
    }
    check(editor_.session.undo().ok && editor_.session.document() == before, "shared Curve drag undo");
  }
  return passed;
}

void DesktopHarnessWindow::run_editing_history_smoke() {
  bool passed = true;
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "UI-007: %s\n", label); }
  };
  check(run_tool_shortcut_smoke(), "shared tool shortcut routing and primitive completion");
  check(run_color_key_smoke(), "hold-C adjusts the selected Fill colors");
  const auto key = [](QObject* target, int code, Qt::KeyboardModifiers mods = Qt::NoModifier,
                      QString text = {}) {
    if (code == Qt::Key_Z && mods.testFlag(Qt::ControlModifier)) {
      QKeyEvent shortcut(QEvent::ShortcutOverride, code, mods, text);
      QApplication::sendEvent(target, &shortcut);
    }
    QKeyEvent press(QEvent::KeyPress, code, mods, text);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, code, mods, text);
    QApplication::sendEvent(target, &release);
  };
  // Exercise the desktop callbacks: a picker-only fixture cannot detect an
  // editor transaction left open by mismatched begin/commit/cancel owners.
  check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok, "quick color fixture");
  const auto color_owner = *editor_.session.selection().primary;
  check(editor_.appearance.add_appearance_entry({vecto::core::AppearanceOwnerKind::base, color_owner},
        vecto::core::AppearanceEntryKind::stroke).ok, "quick Stroke fixture");
  sync_panels(); activateWindow(); QApplication::processEvents();
  const auto click = [](QWidget& widget) {
    const QPoint point = widget.rect().center();
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
      QMouseEvent event(type, point, widget.mapToGlobal(point), Qt::LeftButton,
          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(&widget, &event);
    }
    QApplication::processEvents();
  };
  for (auto* control : {quick_fields_->fill(), quick_fields_->stroke()}) {
    click(control->colorAnchor());
    check(quick_fields_->color_picker()->isVisible() && editor_.session.transaction_active(), "quick color picker opens");
    click(*context_);
    check(!quick_fields_->color_picker()->isVisible() && !editor_.session.transaction_active(),
          "outside-click dismissal finishes quick color edit");
    click(control->colorAnchor());
    check(quick_fields_->color_picker()->isVisible() && editor_.session.transaction_active(),
          "quick color picker reopens without reselection");
    key(quick_fields_->color_picker(), Qt::Key_Escape); QApplication::processEvents();
    check(!quick_fields_->color_picker()->isVisible() && !editor_.session.transaction_active(),
          "Escape finishes quick color edit");
    click(control->colorAnchor());
    check(quick_fields_->color_picker()->isVisible() && editor_.session.transaction_active(),
          "quick color picker reopens after Escape");
    quick_fields_->color_picker()->hide(); QApplication::processEvents();
    check(!editor_.session.transaction_active() && editor_.session.selection().primary == color_owner,
          "quick color picker leaves selection intact and transaction closed");
  }
  check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok, "numeric fixture");
  const auto rectangle = *editor_.session.selection().primary;
  const double original_x = editor_.session.document().find_primitive(rectangle)->transform.position.x;
  sync_panels(); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->transform_attributes());
  activateWindow(); QApplication::processEvents();
  auto* spin = attributes_panel_->transform_attributes()->findChild<QDoubleSpinBox*>(QStringLiteral("transform.position.x"));
  check(spin != nullptr, "production transform field");
  if (spin) {
    spin->setFocus(Qt::ShortcutFocusReason); QApplication::processEvents();
    auto* line = spin->findChild<QLineEdit*>();
    if (line) {
      const QPoint value_point(line->width()-12, line->height()/2);
      for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent click(type, value_point, line->mapToGlobal(value_point), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(line, &click);
      }
      QApplication::processEvents();
      check(!line->isReadOnly(), "numeric typing activated");
      key(line, Qt::Key_A, Qt::ControlModifier);
      for (const auto c : QStringLiteral("125")) key(line, c.unicode(), Qt::NoModifier, QString(c));
      check(editor_.session.document().find_primitive(rectangle)->transform.position.x == 125.0, "typing streams intent");
      auto* native_window = line->window()->windowHandle();
      check(native_window != nullptr, "numeric native keyboard window");
      QElapsedTimer timer; timer.start();
      for (int i = 0; i < 10; ++i) {
        auto* target = i % 2 == 0 && native_window ? static_cast<QObject*>(native_window) : line;
        key(target, Qt::Key_Z, Qt::ControlModifier);
        check(editor_.session.document().find_primitive(rectangle)->transform.position.x == original_x && spin->value() == original_x,
              "Ctrl+Z with numeric focus updates intent and display");
        key(target, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        check(editor_.session.document().find_primitive(rectangle)->transform.position.x == 125.0 && spin->value() == 125.0,
              "Ctrl+Shift+Z with numeric focus restores intent and display");
        check(history_spin_box(QApplication::focusWidget()) == spin && !line->isReadOnly(),
              "history retains numeric typing focus");
      }
      std::fprintf(stdout, "20 focused numeric history actions: %.3f ms\n", timer.nsecsElapsed()/1e6);
      QInputMethodEvent preedit(QStringLiteral("a"), {});
      QApplication::sendEvent(line, &preedit);
      key(native_window ? static_cast<QObject*>(native_window) : line, Qt::Key_Z, Qt::ControlModifier);
      check(editor_.session.document().find_primitive(rectangle)->transform.position.x == 125.0, "IME preedit protects history");
      QInputMethodEvent cancel; QApplication::sendEvent(line, &cancel);
    }
  }
  canvas_->setFocus(); QApplication::processEvents();
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  check(editor_.creation.create_deformer(vecto::core::DeformerKind::spirograph).ok, "Cycle Length fixture");
  const auto spirograph = *editor_.session.selection().primary;
  const double default_cycle = editor_.session.document().find_bend(spirograph)->spirograph.cycle_length;
  const double original_cycle = 349.23456789;
  check(editor_.properties.set_properties({{std::string(vecto::core::kSpirographCycleLength), original_cycle}}).ok,
        "Cycle Length precision fixture");
  sync_panels(); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());
  auto* cycle = attributes_panel_->bend_attributes()->findChild<QDoubleSpinBox*>(QString::fromUtf8(
      vecto::core::kSpirographCycleLength.data(), vecto::core::kSpirographCycleLength.size()));
  check(cycle && cycle->isVisible() && !cycle->keyboardTracking(), "production deferred Cycle Length field");
  if (cycle) {
    attributes_panel_->bend_attributes_scroll()->ensureWidgetVisible(cycle);
    cycle->setFocus(); QApplication::processEvents();
    auto* line = cycle->findChild<QLineEdit*>();
    check(line != nullptr, "Cycle Length editor");
    if (line) {
      const QPoint point(line->width() - 12, line->height() / 2);
      for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent click(type, point, line->mapToGlobal(point), Qt::LeftButton,
            type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(line, &click);
      }
      QApplication::processEvents();
      check(!line->isReadOnly(), "Cycle Length typing activated");
      const auto matches = [&](double value) {
        const auto* bend = editor_.session.document().find_bend(spirograph);
        // Active typing shows the full-precision value; the idle field shows two decimals.
        const double shown = line->isReadOnly() ? std::round(value * 100.0) / 100.0 : value;
        const bool ok = bend && bend->spirograph.cycle_length == value && cycle->value() == value &&
            line->locale().toDouble(line->text()) == shown;
        if (!ok)
          std::fprintf(stderr, "  Cycle Length expected=%.8f intent=%.8f field=%.8f text=%s\n", value,
                       bend ? bend->spirograph.cycle_length : -1.0, cycle->value(), qPrintable(line->text()));
        return ok;
      };
      auto* native_window = line->window()->windowHandle();
      check(native_window != nullptr, "Cycle Length native keyboard window");
      key(line, Qt::Key_Z, Qt::ControlModifier);
      check(matches(default_cycle), "active rounded Cycle Length does not create a phantom edit before Undo");
      key(line, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
      check(matches(original_cycle), "active rounded Cycle Length preserves Redo precision");
      key(line, Qt::Key_A, Qt::ControlModifier);
      // Type in the field's locale (decimal comma in en-NL, for example).
      const QString typed = QStringLiteral("349.2").replace(u'.', line->locale().decimalPoint());
      for (const auto c : typed) key(line, c.unicode(), Qt::NoModifier, QString(c));
      check(editor_.session.document().find_bend(spirograph)->spirograph.cycle_length == original_cycle,
            "Cycle Length draft is pending before Undo");
      for (int i = 0; i < 4; ++i) {
        auto* target = i % 2 == 0 && native_window ? static_cast<QObject*>(native_window) : line;
        key(target, Qt::Key_Z, Qt::ControlModifier);
        check(matches(original_cycle), "Cycle Length active typing Undo restores intent and display");
        key(target, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        check(matches(349.2), "Cycle Length active typing Redo restores intent and display");
        check(history_spin_box(QApplication::focusWidget()) == cycle && !line->isReadOnly(),
              "Cycle Length history keeps the input active");
      }
    }
  }
  canvas_->setFocus(); QApplication::processEvents();
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  const auto baseline = editor_.session.document();
  header_->search()->setText({}); header_->search()->setFocus(Qt::ShortcutFocusReason);
  for (const auto c : QStringLiteral("xyz")) key(header_->search(), c.unicode(), Qt::NoModifier, QString(c));
  key(header_->search(), Qt::Key_Z, Qt::ControlModifier);
  check(header_->search()->text().isEmpty(), "draft text undo");
  key(header_->search(), Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
  check(header_->search()->text() == QStringLiteral("xyz") && editor_.session.document() == baseline, "draft redo does not undo document");
  key(header_->search(), Qt::Key_Escape); canvas_->setFocus();
  check(application_menus_->redo_action()->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), "Redo menu chord");
  check(editor_.creation.create_text({300,300}).ok, "Text fixture");
  if (!editor_.session.text_edit()) { QApplication::exit(1); return; }
  const auto text = editor_.session.text_edit()->owner;
  check(editor_.text.replace_text_selection("Text").ok && editor_.text.commit_text_edit().ok, "Text fixture content");
  canvas_->submit_scene(); sync_panels(); QApplication::processEvents();
  const auto view_before = canvas_->view_point_for_world({300,300});
  const auto scale_before = canvas_->zoom_scale();
  QModelIndex row = object_manager_->tree()->rowIndex(QString::fromStdString(text.text()));
  check(row.isValid(), "Text thumbnail row");
  if (row.isValid()) {
    object_manager_->tree()->scrollTo(row); QApplication::processEvents();
    const bool expanded = object_manager_->tree()->isExpanded(row);
    const auto point = hierarchy_swatch_rect(object_manager_->tree()->visualRect(row), row.data(kHierarchyDepthRole).toInt()).center();
    QMouseEvent dbl(QEvent::MouseButtonDblClick, point, object_manager_->tree()->viewport()->mapToGlobal(point),
                   Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(object_manager_->tree()->viewport(), &dbl); QApplication::processEvents();
    check(editor_.session.text_edit() && editor_.session.text_edit()->owner == text && canvas_->text_editor_widget().isVisible(), "thumbnail enters typing");
    check(canvas_->zoom_scale() == scale_before && canvas_->view_point_for_world({300,300}) == view_before,
          "Text double click never frames");
    row = object_manager_->tree()->rowIndex(QString::fromStdString(text.text()));
    check(row.isValid() && object_manager_->tree()->isExpanded(row) == expanded, "Text double click preserves disclosure");
    auto* input = &canvas_->text_editor_widget();
    input->setFocus(); key(input, Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
#ifdef _WIN32
    QDir().mkpath(QStringLiteral("evidence/ui/UI-007"));
    settle_compositor_for_capture();
    const auto capture = externally_composed_native_widget(*this);
    const bool captured = !capture.isNull() && capture.save(QStringLiteral("evidence/ui/UI-007/typing.png"));
    if (!captured) std::fprintf(stderr, "UI-007 native capture unavailable: %dx%d, error %lu\n", capture.width(), capture.height(), GetLastError());
    if (QApplication::arguments().contains(QStringLiteral("--require-editing-capture")))
      check(captured, "typing capture");
#endif
    check(editor_.session.document().find_text(text)->content == "Textx", "thumbnail accepts typing");
    key(input, Qt::Key_Z, Qt::ControlModifier);
    if (!editor_.session.document().find_text(text)) {
      check(false, "typing undo must not delete Text owner"); QApplication::exit(1); return;
    }
    check(editor_.session.document().find_text(text)->content == "Text" && editor_.session.text_edit(), "canvas typing undo");
    key(input, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    check(editor_.session.document().find_text(text) && editor_.session.document().find_text(text)->content == "Textx" && editor_.session.text_edit(), "canvas typing redo");
    key(input, Qt::Key_Escape);
    check(editor_.session.document().find_text(text) && editor_.session.document().find_text(text)->content == "Text", "typing Escape retains cancellation");
    canvas_->begin_text_edit_object(text);
    // Window-manager focus-stealing prevention can ignore activateWindow() on X11.
    QApplication::processEvents(); // settle the text overlay window before refocusing the shell
    activateWindow();
    // X11 activation is asynchronous and the window manager may activate the text overlay
    // after the shell; the tree must own focus before its key reaches the shortcut filter.
    QElapsedTimer activation; activation.start();
    qint64 requested = 0;
    while ((!isActiveWindow() || QApplication::focusWidget() != object_manager_->tree()) &&
           activation.elapsed() < 2000) {
      if (!isActiveWindow() && activation.elapsed() - requested > 100) {
        activateWindow(); requested = activation.elapsed();
      }
      object_manager_->tree()->setFocus();
      QApplication::processEvents(); QThread::msleep(1);
    }
    key(object_manager_->tree(), Qt::Key_V, Qt::NoModifier, QStringLiteral("v"));
    check(tool_rail_->move_tool()->isChecked() && !editor_.session.text_edit(),
          "Object Manager tool shortcut finishes an unfocused canvas text session");
  }
  std::fprintf(stdout, "UI-007 editing history: %s\n", passed ? "pass" : "fail");
  std::fflush(stdout);
  if (passed && QApplication::arguments().contains(QStringLiteral("--keep-open"))) {
    canvas_->begin_text_edit_object(text);
    return;
  }
  QApplication::exit(passed ? 0 : 1);
}

void DesktopHarnessWindow::setup_noise_warp_demo() {
  (void)editor_.creation.create_rectangle();
  const auto created = editor_.creation.create_noise();
  if (!created.ok) return;
  (void)editor_.properties.set_properties({
      {std::string(vecto::core::kNoiseDirection), std::string("normal")},
      {std::string(vecto::core::kNoiseStrength), 22.0},
      {std::string(vecto::core::kScalarNoiseFrequency), 5.0}}, "Noise Warp demo");
}

void DesktopHarnessWindow::setup_grid_warp_demo() {
  (void)editor_.creation.create_rectangle();
  const auto created = editor_.creation.create_grid_warp();
  if (!created.ok || !editor_.session.selection().primary) return;
  const auto id = *editor_.session.selection().primary;
  const auto* grid = editor_.session.document().find_bend(id);
  if (!grid) return;
  auto knots = grid->grid_knots;
  knots[5].position = {0.25, 0.42}; knots[6].position = {0.72, 0.25};
  knots[9].position = {0.38, 0.72}; knots[10].position = {0.68, 0.65};
  (void)editor_.deformers.set_grid_warp_knots(id, std::move(knots));
}

void DesktopHarnessWindow::open_physics_demo(const QString& path) {
  const auto result = editor_.session.open(std::filesystem::path(path.toStdWString()));
  if (!result.ok) { show_warning(QString::fromStdString(result.message)); return; }
  std::vector<vecto::core::Uuid> bodies;
  for (const auto& body : editor_.session.document().physics.rigid_bodies())
    if (body.mode == vecto::core::RigidBodyMode::dynamic) bodies.push_back(body.owner);
  if (!bodies.empty()) (void)editor_.session.set_selection(bodies,bodies.front());
  if(!editor_.session.document().physics.physics_constraints().empty()) {
    const auto id=editor_.session.document().physics.physics_constraints().front().id;(void)editor_.session.set_selection({id},id);
  }
  if(!editor_.session.document().physics.ropes().empty()){const auto id=editor_.session.document().physics.ropes()[0].owner;(void)editor_.session.set_selection({id},id);}
  if(!editor_.session.document().physics.physics_forces().empty()){const auto id=editor_.session.document().physics.physics_forces().back().id;(void)editor_.session.set_selection({id},id);}
  sync_panels(); attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->physics_attributes_scroll());
  if (auto* action = findChild<QAction*>(QStringLiteral("ShowCollisionShapes"))) action->setChecked(editor_.session.document().physics.ropes().empty());
  canvas_->submit_scene();
  show_status(QStringLiteral("Physics demo · press Play to simulate; Reset restores the initial pose"));
  if (QApplication::arguments().contains(QStringLiteral("--physics-bake-demo"))) {
    show_status(QStringLiteral("Editable motion demo · Create > Physics > Bake Physics to Transform Keys · Undo restores simulation"));
    QTimer::singleShot(800, this, [this] {
      vecto::ui::windows::show_physics_bake(editor_, [this] { canvas_->submit_scene(); sync_panels(); }, this);
    });
  }
}

}  // namespace vecto_desktop
