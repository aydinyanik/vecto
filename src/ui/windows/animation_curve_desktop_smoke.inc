  void run_animation_curve_smoke(const QString& output) {
    using namespace vecto::core;
    smoke_ = true;
    auto finish = [&](bool ok, const char* reason) {
      QDir().mkpath(output);
      QFile report(output + QStringLiteral("/desktop-smoke.json"));
      if (report.open(QIODevice::WriteOnly)) {
        report.write(QStringLiteral("{\"passed\":%1,\"reason\":\"%2\",\"timeline_height\":%3,\"gpu_capture\":false}\n")
            .arg(ok ? QStringLiteral("true") : QStringLiteral("false"))
            .arg(QString::fromLatin1(reason)).arg(timeline_->height()).toUtf8());
      }
      QApplication::exit(ok ? 0 : 1);
    };
    if (!editor_.session.new_document().ok || !editor_.creation.create_rectangle().ok) {
      finish(false, "fixture creation failed"); return;
    }
    const auto owner = *editor_.session.selection().primary;
    if (!editor_.timeline.set_auto_key(true).ok ||
        !editor_.properties.set_properties({{std::string(kTransformPositionX), 300.0}}).ok ||
        !editor_.timeline.set_current_frame(30).ok ||
        !editor_.properties.set_properties({{std::string(kTransformPositionX), 800.0}}).ok ||
        !editor_.timeline.set_auto_key(false).ok) {
      finish(false, "animation fixture failed"); return;
    }
    // A translating object's pivot hit target must travel with its displayed box,
    // including between keys, rather than staying at the authored base position.
    std::optional<QPointF> pivot_offset;
    for (const int frame : {0, 15, 30}) {
      if (!editor_.timeline.set_current_frame(frame).ok) {
        finish(false, "pivot scrub failed"); return;
      }
      sync_panels();
      const auto pivot = canvas_->transform_handle_geometry(9);
      if (!pivot) { finish(false, "animated pivot handle missing"); return; }
      const QPointF offset = QPointF(pivot->center()) - canvas_->selection_overlay().selection_quad()[0];
      if (pivot_offset && std::hypot(offset.x() - pivot_offset->x(), offset.y() - pivot_offset->y()) > 2) {
        finish(false, "pivot does not follow sampled object"); return;
      }
      pivot_offset = offset;
    }
    // Selecting an animated object must not flush its sampled position through
    // the authored move path. Exercise the production canvas, including jitter,
    // then prove the same gesture still commits and undoes a real drag.
    const auto before_click = editor_.session.document();
    const auto click_history = editor_.session.undo_size();
    const auto quad = canvas_->selection_overlay().selection_quad();
    const QPointF interior = quad[0] + (quad[1] - quad[0]) * 0.3 + (quad[3] - quad[0]) * 0.3;
    const auto canvas_mouse = [&](QEvent::Type type, QPointF point) {
      QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &event);
    };
    canvas_mouse(QEvent::MouseButtonPress, interior);
    canvas_mouse(QEvent::MouseMove, interior + QPointF(1, 1));
    canvas_mouse(QEvent::MouseButtonRelease, interior + QPointF(1, 1));
    if (editor_.session.document() != before_click || editor_.session.undo_size() != click_history ||
        editor_.session.transaction_active() || editor_.session.selection().primary != owner) {
      finish(false, "animated selection click authored intent or history"); return;
    }
    const QPointF destination = interior + QPointF(32, 16);
    canvas_mouse(QEvent::MouseButtonPress, interior);
    canvas_mouse(QEvent::MouseMove, destination);
    canvas_mouse(QEvent::MouseButtonRelease, destination);
    if (editor_.session.document() == before_click || editor_.session.undo_size() != click_history + 1 ||
        editor_.session.transaction_active() || !editor_.session.undo().ok || editor_.session.document() != before_click) {
      finish(false, "animated selection drag did not commit and undo exactly once"); return;
    }
    sync_panels();
    const auto* track = editor_.session.document().find_base_animation_track(owner, kTransformPositionX);
    const TrackKeyRef key{track->id, track->keys.front().id};
    (void)editor_.timeline.select_timeline_key(key);
    workspace_.animation_mode = true;
    workspace_.timeline_expanded = true;
    workspace_.timeline_height = 180; // A legacy workspace must gain enough room.
    sync_panels(); apply_layout();
    auto* mode = timeline_->transport()->findChild<QComboBox*>(QStringLiteral("timelineMode"));
    mode->setCurrentIndex(1);
    auto* graph = dynamic_cast<FCurveCanvas*>(timeline_->transport()->findChild<QWidget*>(QStringLiteral("fcurveCanvas")));
    QApplication::processEvents();
    workspace_docks_->activatePanel(QStringLiteral("attributes"));
    const auto* track_before = attributes_panel_->animation_track_attributes()->findChild<QComboBox*>("animation.track.before");
    const auto* track_offset = attributes_panel_->animation_track_attributes()->findChild<QDoubleSpinBox*>("animation.track.offset");
    if (attributes_panel_->tabs()->currentWidget() != attributes_panel_->animation_track_attributes() || !track_before || !track_before->isVisible() ||
        !track_offset || !track_offset->isVisible()) {
      finish(false, "selected track attributes are not visible in the Attribute Editor"); return;
    }
    if (!graph || !graph->isVisible() || graph->height() < 100 ||
        !timeline_->rect().contains(QRect(graph->mapTo(timeline_, QPoint()), graph->size()))) {
      finish(false, "native graph layout is clipped"); return;
    }
    const auto original_height = timeline_->height();
    const auto isolated_resize_strip = [this] {
      const QRect edge(timeline_->resize_handle()->mapTo(this, QPoint()), timeline_->resize_handle()->size());
      const QRect content(timeline_->transport()->mapTo(this, QPoint()), timeline_->transport()->size());
      return timeline_->resize_handle()->parentWidget() == timeline_ &&
          timeline_->geometry().contains(edge) && !edge.intersects(canvas_->geometry()) &&
          !edge.intersects(content);
    };
    if (!isolated_resize_strip()) {
      finish(false, "resize strip overlaps native canvas or timeline content"); return;
    }
    const QPointF grip(300, 4);
    const auto global_grip = timeline_->resize_handle()->mapToGlobal(grip);
    QMouseEvent press(QEvent::MouseButtonPress, grip, global_grip,
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(timeline_->resize_handle(), &press);
    // Exercise both directions and overlapping one-pixel moves, which the old
    // transparent sibling could copy from the previous ruler into the boundary.
    for (int offset : {1, 2, 39, 12, 0, -1, 75}) {
      QMouseEvent step(QEvent::MouseMove, grip - QPointF(0, offset),
          global_grip - QPointF(0, offset), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(timeline_->resize_handle(), &step);
      QApplication::processEvents();
      if (!isolated_resize_strip()) {
        finish(false, "resize strip overlaps after native drag step"); return;
      }
    }
    QMouseEvent move(QEvent::MouseMove, grip - QPointF(0, 120), global_grip - QPointF(0, 120),
                      Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(timeline_->resize_handle(), &move);
    QMouseEvent release(QEvent::MouseButtonRelease, grip, global_grip - QPointF(0, 120),
                         Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(timeline_->resize_handle(), &release);
    if (timeline_->height() != original_height + 120) {
      finish(false, "native timeline resize failed"); return;
    }
    graph->setFocus();
    QKeyEvent remove(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(graph, &remove);
    track = editor_.session.document().find_base_animation_track(key.track);
    if (!editor_.session.document().find_primitive(owner) || !track || track->keys.size() != 1) {
      finish(false, "native Delete ownership failed"); return;
    }
    if (!editor_.session.undo().ok || !editor_.timeline.select_timeline_key(key).ok) {
      finish(false, "native key undo failed"); return;
    }
    sync_panels(); graph->frameAll();
    const auto baseline = editor_.session.document();
    const auto handle = graph->tangentPoint(key, false);
    if (!handle) { finish(false, "native handle missing"); return; }
    auto mouse = [&](QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons held) {
      QMouseEvent event(type, at, graph->mapToGlobal(at), button, held, Qt::NoModifier);
      QApplication::sendEvent(graph, &event);
    };
    mouse(QEvent::MouseButtonPress, *handle, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, *handle + QPointF(0, -20), Qt::NoButton, Qt::LeftButton);
    // The graph applies pointer moves through its paced pointer updates, not synchronously.
    QElapsedTimer streamed; streamed.start();
    while (editor_.session.transaction_active() && editor_.session.document() == baseline &&
           streamed.elapsed() < 1000)
      QApplication::processEvents(QEventLoop::AllEvents, 5);
    if (!editor_.session.transaction_active() || editor_.session.document() == baseline) {
      finish(false, "native tangent gesture did not stream"); return;
    }
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(graph, &escape);
    mouse(QEvent::MouseButtonRelease, *handle + QPointF(0, -20), Qt::LeftButton, Qt::NoButton);
    if (editor_.session.transaction_active() || editor_.session.document() != baseline) {
      finish(false, "native Escape ownership failed"); return;
    }
    const auto source_track = *editor_.session.document().find_base_animation_track(key.track);
    const auto curve_point = graph->graphPoint(15, std::get<double>(*sample_track(source_track, 15)));
    QMouseEvent insert_press(QEvent::MouseButtonPress, curve_point, graph->mapToGlobal(curve_point),
        Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    QApplication::sendEvent(graph, &insert_press);
    QMouseEvent insert_release(QEvent::MouseButtonRelease, curve_point, graph->mapToGlobal(curve_point),
        Qt::LeftButton, Qt::NoButton, Qt::ControlModifier);
    QApplication::sendEvent(graph, &insert_release);
    const auto* inserted_track = editor_.session.document().find_base_animation_track(key.track);
    if (inserted_track->keys.size() != source_track.keys.size() + 1) {
      finish(false, "native Ctrl-click curve insertion failed"); return;
    }
    for (int f = 0; f < 30; ++f) {
      if (std::abs(std::get<double>(*sample_track(*inserted_track, f)) -
                   std::get<double>(*sample_track(source_track, f))) > 1e-7) {
        finish(false, "native curve changed after insertion"); return;
      }
    }
    const auto label = graph->playheadLabelRect().center();
    const double dx = graph->graphPoint(20, 0).x() - graph->graphPoint(30, 0).x();
    mouse(QEvent::MouseButtonPress, label, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, label + QPointF(dx, 0), Qt::NoButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, label + QPointF(dx, 0), Qt::LeftButton, Qt::NoButton);
    if (editor_.timeline.current_frame() != 20) {
      finish(false, "native labeled playhead drag failed"); return;
    }
    (void)editor_.timeline.begin_key_transaction("Native tangent edit");
    (void)editor_.timeline.stream_selected_key_tangents(AnimationTangentMode::unified, 0, 0);
    (void)editor_.session.commit_transaction();
    (void)editor_.timeline.set_current_frame(15);
    canvas_->submit_scene(); sync_panels();
    if (editor_.frame.scene().items.empty()) {
      finish(false, "native evaluated frame is missing"); return;
    }
    graph->frameAll();
    auto* speed = timeline_->findChild<QPushButton*>(QStringLiteral("fcurveSpeedToggle"));
    if (!speed || speed->isChecked()) { finish(false, "native Speed toggle missing or not initially off"); return; }
    const auto before_speed = editor_.session.document();
    const auto speed_position = QPointF(speed->rect().center());
    QMouseEvent speed_press(QEvent::MouseButtonPress, speed_position, speed->mapToGlobal(speed_position),
        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent speed_release(QEvent::MouseButtonRelease, speed_position, speed->mapToGlobal(speed_position),
        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(speed, &speed_press); QApplication::sendEvent(speed, &speed_release);
    if (!graph->speedVisible() || editor_.session.document() != before_speed) {
      finish(false, "native Speed toggle failed"); return;
    }
    auto* overview = dynamic_cast<TimelineOverview*>(timeline_->transport()->findChild<QWidget*>(QStringLiteral("timelineOverview")));
    auto* range = dynamic_cast<TimelinePowerSlider*>(timeline_->transport()->findChild<QWidget*>(QStringLiteral("timelinePowerSlider")));
    if (!overview || !range || overview->displayedKeyCount() == 0) {
      finish(false, "native animation palette missing"); return;
    }
    (void)editor_.timeline.set_preview_range(0, 40); sync_panels();
    QApplication::processEvents();
    QDir().mkpath(output);
    if (!timeline_->transport()->grab().save(output + QStringLiteral("/desktop-timeline.png"))) {
      finish(false, "native timeline capture failed"); return;
    }
    if (!grab().save(output + QStringLiteral("/desktop-window.png"))) {
      finish(false, "native timeline parent capture failed"); return;
    }
#include "animation_elastic_tail_desktop_smoke.inc"
    finish(true, "production layout, tangent/elastic-tail gestures and keyboard ownership verified");
  }
