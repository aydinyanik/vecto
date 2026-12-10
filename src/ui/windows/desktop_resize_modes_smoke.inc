  void run_canvas_resize_modes_smoke() {
    using namespace vecto::core;
    bool passed = true;
    const auto check = [&](bool ok, const char* message) {
      if (!ok) { passed = false; std::fprintf(stderr, "CANVAS-004 native: %s\n", message); }
    };
    const auto wait = [](int ms) {
      QElapsedTimer timer; timer.start();
      while (timer.elapsed() < ms) { QApplication::processEvents(); Sleep(2); }
    };
    const auto key = [&](int code) {
      QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &press);
      QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &release);
      QApplication::processEvents();
    };
    const auto mouse = [&](QEvent::Type type, QPointF point) {
      QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &event);
    };
    // Opt-in timing only: no captures or changes to the correctness smoke below.
    if (QApplication::arguments().contains(QStringLiteral("--canvas-resize-perf"))) {
      resize(1100, 760); activateWindow(); wait(800);
      std::fprintf(stdout, "CANVAS-PERF window=%dx%d dpr=%.3f screen_hz=%.3f; "
          "2 warmups, 5 measured repetitions, 10 moves; not input-to-present\n",
          width(), height(), devicePixelRatioF(), screen()->refreshRate());
      struct Sample {
        double send{}, pump{}, evaluation{}, renderer{}, overlay{};
        std::uint64_t frames{}, updates{}, applied{}, publications{}, misses{}, rebuilt{};
      };
      for (int fixture = 0; fixture < 8; ++fixture) {
        check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok,
              "performance new document");
        const bool parent_fixture = fixture >= 5;
        if (fixture == 3 || fixture == 4) {
          check(editor_.creation.create_circle().ok, "performance circle");
          if (fixture == 4) check(editor_.paths.convert_selection_to_curves().ok, "performance curve");
        } else {
          check(editor_.creation.create_rectangle().ok, "performance rectangle");
        }
        if (parent_fixture) {
          const auto first = *editor_.session.selection().primary;
          check(editor_.creation.create_circle(CreationMode::sibling).ok && editor_.properties.set_properties({
              {std::string(kTransformPositionX), 610.0}}).ok, "performance second child");
          const auto second = *editor_.session.selection().primary;
          check(editor_.session.set_selection({first, second}, first).ok && editor_.creation.create_group().ok &&
              editor_.properties.set_properties({{std::string(kTransformRotation), 27.0}}).ok,
              "performance rotated parent");
        }
        if (fixture == 1 || fixture == 2) {
          check(editor_.timeline.set_auto_key(true).ok && editor_.timeline.set_current_frame(10).ok,
                "performance Auto Key");
        }
        canvas_->activate_move_tool();
        editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
        editor_.tools.set_canvas_resize_mode(fixture == 1 || fixture == 7
            ? CanvasResizeMode::transform : CanvasResizeMode::shape);
        sync_panels(); canvas_->fit_canvas(); wait(800);
        const auto before = editor_.session.document();
        const auto selected = *editor_.session.selection().primary;
        const char* names[]{"rectangle-shape", "rectangle-transform-autokey",
            "rectangle-shape-autokey", "circle-shape", "curve-shape",
            "parent-move", "parent-rotate", "parent-scale"};
        std::fprintf(stdout, "CANVAS-PERF fixture=%s canvas=%dx%d items=%zu\n",
            names[fixture], canvas_->width(), canvas_->height(), editor_.frame.scene().items.size());
        for (int repetition = -2; repetition < 5; ++repetition) {
          QElapsedTimer refresh_timer; refresh_timer.start();
          sync_panels();
          const double refresh_ms = refresh_timer.nsecsElapsed() / 1e6;
          canvas_->setFocus(); wait(650); // Drain the 500 ms final-quality callback before sampling.
          const int gesture = fixture == 5 ? -1 : fixture == 6 ? 8 : 4;
          const auto quad = canvas_->selection_overlay().selection_quad();
          const auto handle = gesture < 0 ? std::optional<QRect>{}
              : canvas_->transform_handle_geometry(gesture);
          if (gesture >= 0 && !handle) { check(false, "performance handle"); break; }
          const QPointF start = handle ? QPointF(handle->center()) : quad[0] * 0.6 + quad[2] * 0.4;
          const QPointF delta = gesture == 8 ? QPointF(45, 12)
              : parent_fixture ? QPointF(33, 23) : QPointF(30, 20);
          mouse(QEvent::MouseButtonPress, start);
          check(editor_.session.transaction_active(), "performance gesture starts transaction");
          std::vector<Sample> samples;
          samples.reserve(10);
          for (int i = 1; i <= 10; ++i) {
            const auto eval_before = editor_.frame.metrics();
            const auto render_before = canvas_->metrics();
            const auto pointer_before = canvas_->pointer_frame_metrics();
            QElapsedTimer timer; timer.start();
            mouse(QEvent::MouseMove, start + delta * (i / 10.0));
            const double send_ms = timer.nsecsElapsed() / 1e6;
            timer.restart();
            QApplication::processEvents();
            const double pump_ms = timer.nsecsElapsed() / 1e6;
            const auto eval_after = editor_.frame.metrics();
            const auto render_after = canvas_->metrics();
            samples.push_back({send_ms, pump_ms,
                eval_after.cumulative_duration_ms - eval_before.cumulative_duration_ms,
                render_after.last_renderer_duration_ms, render_after.last_overlay_duration_ms,
                render_after.frames_presented - render_before.frames_presented,
                eval_after.updates - eval_before.updates,
                canvas_->pointer_frame_metrics().updates_applied - pointer_before.updates_applied,
                eval_after.scene_publications - eval_before.scene_publications,
                eval_after.path_misses - eval_before.path_misses,
                eval_after.scene_items_rebuilt - eval_before.scene_items_rebuilt});
          }
          mouse(QEvent::MouseButtonRelease, start + delta); wait(650);
          check(editor_.session.selection().primary == selected && editor_.session.document() != before,
                "performance gesture changes selected fixture");
          check(editor_.session.undo().ok && editor_.session.document() == before, "performance restores identical fixture");
          if (repetition >= 0) {
            std::fprintf(stdout, "CANVAS-PERF refresh fixture=%s rep=%d ms=%.6f\n",
                names[fixture], repetition, refresh_ms);
            for (std::size_t i = 0; i < samples.size(); ++i) {
              const auto& s = samples[i];
              // Last draw timings are valid only with frames>0; with >1 they omit earlier draws.
              std::fprintf(stdout, "CANVAS-PERF sample fixture=%s rep=%d i=%zu send=%.6f pump=%.6f "
                  "eval=%.6f render_last=%.6f overlay_last=%.6f frames=%llu updates=%llu "
                  "applied=%llu publications=%llu misses=%llu rebuilt=%llu\n",
                  names[fixture], repetition, i, s.send, s.pump, s.evaluation, s.renderer, s.overlay,
                  static_cast<unsigned long long>(s.frames), static_cast<unsigned long long>(s.updates),
                  static_cast<unsigned long long>(s.applied), static_cast<unsigned long long>(s.publications),
                  static_cast<unsigned long long>(s.misses), static_cast<unsigned long long>(s.rebuilt));
            }
          }
        }
      }
      std::fprintf(stdout, "CANVAS-PERF fixture checks: %s\n", passed ? "pass" : "fail");
      std::fflush(stdout); QApplication::exit(passed ? 0 : 1); return;
    }
    std::vector<double> sample_ms;
    const auto drag = [&](bool cancel = false) {
      sync_panels(); canvas_->setFocus(); wait(25);
      const auto handle = canvas_->transform_handle_geometry(4);
      if (!handle) { check(false, "resize handle available"); return; }
      const QPointF start = handle->center();
      mouse(QEvent::MouseButtonPress, start);
      for (int i = 1; i <= 10; ++i) {
        QElapsedTimer timer; timer.start();
        mouse(QEvent::MouseMove, start + QPointF(i*3, i*2));
        QApplication::processEvents();
        sample_ms.push_back(timer.nsecsElapsed()/1e6);
      }
      if (cancel) key(Qt::Key_Escape);
      mouse(QEvent::MouseButtonRelease, start + QPointF(30,20));
      wait(35);
    };
    const QString root = QStringLiteral("evidence/ui/CANVAS-004/");
    QDir().mkpath(root);
    const auto capture = [&](const QString& name) {
      settle_compositor_for_capture();
      const auto image = externally_composed_native_widget(*this);
      const bool ok = !image.isNull() && image.save(root + name + QStringLiteral(".png"));
      if (!ok) std::fprintf(stderr,"CANVAS-004 native capture unavailable\n");
      if (QApplication::arguments().contains(QStringLiteral("--require-canvas-resize-capture"))) check(ok, "capture");
    };
    resize(1920,1080); activateWindow();
    check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok, "rectangle fixture");
    const auto rectangle = *editor_.session.selection().primary;
    canvas_->activate_move_tool();
    editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
    sync_panels(); wait(80);
    check(editor_.tools.canvas_resize_mode() == CanvasResizeMode::shape, "Shape default");
    // The mode switch lives in the context toolbar, not under the canvas.
    if (auto* chevron = canvas_->canvas_mode_control()->findChild<QToolButton*>(QStringLiteral("canvasResizeModeMenuButton"))) {
      const QPoint p = chevron->rect().center();
      for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
        QMouseEvent event(type,p,chevron->mapToGlobal(p),Qt::LeftButton,
            type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(chevron,&event);
      }
      wait(30); capture(QStringLiteral("resize-mode-menu"));
      if (auto* menu = QApplication::activePopupWidget()) {
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
        QApplication::sendEvent(menu,&escape);
      }
    } else check(false,"mode dropdown chevron");
    const auto before = editor_.session.document();
    drag();
    const auto* shape = editor_.session.document().find_primitive(rectangle);
    check(shape && shape->width > before.find_primitive(rectangle)->width && shape->transform.scale == Point{1,1},
          "real box drag changes native dimensions");
    check(editor_.session.undo().ok && editor_.session.document() == before, "one-step shape undo");
    drag(true);
    check(editor_.session.document() == before, "Escape restores shape drag");
    editor_.tools.set_canvas_resize_mode(CanvasResizeMode::transform);
    sync_panels(); canvas_->setFocus();
    key(Qt::Key_V); check(editor_.tools.widget_mode() == CanvasWidgetMode::parameter_widgets, "V second slot");
    key(Qt::Key_V); check(editor_.tools.widget_mode() == CanvasWidgetMode::transform_box &&
        editor_.tools.canvas_resize_mode() == CanvasResizeMode::transform, "V back to remembered Transform");
    check(editor_.timeline.set_auto_key(true).ok && editor_.timeline.set_current_frame(10).ok, "Auto Key setup");
    sync_panels();
    auto* notice = canvas_->findChild<QWidget*>(QStringLiteral("canvasTransformAutoKeyNotice"));
    check(notice && !notice->isVisible(), "no notice merely enabling Auto Key");
    drag(); wait(550);
    // Auto Key edits go to tracks: the sampled document shows them, the base stays.
    const auto* transformed = editor_.session.displayed_document().find_primitive(rectangle);
    check(transformed && transformed->width == before.find_primitive(rectangle)->width && transformed->transform.scale.x > 1,
          "Transform leaves native dimensions unchanged");
    check(editor_.session.document().find_base_animation_track(rectangle,kTransformScaleX) &&
          !editor_.session.document().find_base_animation_track(rectangle,kPrimitiveWidth), "transform track, not dimension track");
    check(notice && notice->isVisible(), "Transform resize displays notice");
    capture(QStringLiteral("transform-auto-key"));
    auto* change = notice ? notice->findChild<QPushButton*>(QStringLiteral("switchToShape")) : nullptr;
    const auto keyed = editor_.session.document();
    if (change) {
      const QPoint p = change->rect().center();
      for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
        QMouseEvent event(type,p,change->mapToGlobal(p),Qt::LeftButton,
            type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(change,&event);
      }
    } else check(false,"Switch to Shape action");
    wait(250);
    check(editor_.tools.canvas_resize_mode() == CanvasResizeMode::shape && editor_.session.document() == keyed,
          "switch affects only future gestures");
    drag();
    check(editor_.session.document().find_base_animation_track(rectangle,kPrimitiveWidth) && !notice->isVisible(),
          "Shape Auto Key creates native track without notice");
    capture(QStringLiteral("shape-auto-key"));
    auto* reminder_timer = notice->findChild<QTimer*>(QStringLiteral("autoKeyReminderTimer"));
    check(reminder_timer && reminder_timer->interval() == 30000, "production reminder delay");
    if (reminder_timer) reminder_timer->start(20);
    wait(550);
    auto* disable = notice->findChild<QPushButton*>(QStringLiteral("disableAutoKey"));
    auto* border = canvas_->findChild<QWidget*>(QStringLiteral("canvasAutoKeyBorder"));
    check(notice->isVisible() && disable && disable->isVisible() && border && border->isVisible(),
          "production delayed reminder and active border");
    const QString reminder_evidence = QStringLiteral("evidence/ui/CANVAS-auto-key-reminder/");
    QDir().mkpath(reminder_evidence);
    settle_compositor_for_capture();
    const auto reminder_image = externally_composed_native_widget(*this);
    check(!reminder_image.isNull() && reminder_image.save(reminder_evidence + QStringLiteral("enabled.png")),
          "capture composed auto-key reminder");
    const auto before_disable = editor_.session.document();
    if (disable) disable->click();
    wait(250);
    check(!editor_.timeline.auto_key() && !notice->isVisible() && border && !border->isVisible() &&
          editor_.session.document() == before_disable, "production disable clears feedback without changing keys");
#include "desktop_keyframe_notice_checks.inc"
    check(editor_.timeline.set_auto_key(true).ok, "restore auto key for circle fixture");
    if (reminder_timer) reminder_timer->setInterval(30000);
    check(editor_.session.new_document().ok && editor_.creation.create_circle().ok, "circle fixture");
    const auto circle = *editor_.session.selection().primary;
    sync_panels(); drag();
    check(editor_.session.displayed_document().find_primitive(circle)->width > 240 &&
          editor_.session.displayed_document().find_primitive(circle)->transform.scale == Point{1,1}, "circle native dimensions");
    check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok &&
          editor_.creation.create_circle().ok && editor_.paths.convert_selection_to_curves().ok, "unanimated Curve fixture");
    const auto path = *editor_.session.selection().primary;
    const auto path_before = *editor_.session.document().find_path(path);
    canvas_->activate_move_tool(); editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
    const auto path_world_before = editor_.session.document().world_matrix(path);
    sync_panels(); drag();
    {
      // CANVAS-004: the authored pivot follows the resize and position compensation keeps
      // the object matrix, so origin and position may change; scale, rotation and the
      // world matrix may not.
      const auto* path_after = editor_.session.document().find_path(path);
      const auto path_world_after = editor_.session.document().world_matrix(path);
      bool same_matrix = path_world_before.has_value() && path_world_after.has_value();
      if (same_matrix) {
        for (const Point probe : {Point{0, 0}, Point{100, 0}, Point{0, 100}}) {
          const auto a = transform_point(*path_world_before, probe);
          const auto b = transform_point(*path_world_after, probe);
          same_matrix &= std::hypot(a.x - b.x, a.y - b.y) < 1e-6;
        }
      }
      const bool same_transform = path_after && same_matrix &&
          path_after->transform.scale == path_before.transform.scale &&
          path_after->transform.rotation == path_before.transform.rotation;
      const bool new_contours = path_after && path_after->contours != path_before.contours;
      if (!same_transform || !new_contours) {
        std::fprintf(stderr,
            "CANVAS-004 native: Curve drag same_transform=%d new_contours=%d mode=%d "
            "widget=%d selected=%d undo=%zu\n",
            same_transform, new_contours, static_cast<int>(editor_.tools.canvas_resize_mode()),
            static_cast<int>(editor_.tools.widget_mode()),
            editor_.session.selection().primary == path, editor_.session.undo_size());
      }
      check(same_transform && new_contours, "Curve authors geometry, not scale");
    }
    // The presenter resize is deferred: let the canvas settle before reading handle positions.
    resize(1100,760); sync_panels(); wait(800); capture(QStringLiteral("narrow-shape"));
    check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok, "parent first child");
    const auto first_child = *editor_.session.selection().primary;
    check(editor_.creation.create_circle(CreationMode::sibling).ok && editor_.properties.set_properties({
        {std::string(kTransformPositionX), 610.0}}).ok, "parent second child");
    const auto second_child = *editor_.session.selection().primary;
    check(editor_.session.set_selection({first_child, second_child}, first_child).ok &&
          editor_.creation.create_group().ok && editor_.properties.set_properties({
              {std::string(kTransformRotation), 27.0}}).ok, "rotated populated root Group");
    const auto parent = *editor_.session.selection().primary;
    canvas_->activate_move_tool();
    editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
    sync_panels(); canvas_->fit_canvas(); wait(30);
    const auto parent_before = editor_.session.document();
    // A Group has no native shape dimensions, so it shows the shapeless origin circle
    // (docs/workflows/application-ui.md, CANVAS-004): the crosshair moves, the external
    // handle rotates, and only Transform mode adds the uniform scale handle on the ring.
    // There are no shapeless resize handles and no resize-rejection toast.
    editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape);
    sync_panels(); wait(25);
    check(!canvas_->transform_handle_geometry(4) && !canvas_->transform_handle_geometry(3),
          "Group in Shape mode shows no resize handles");
    check(canvas_->transform_handle_geometry(8) && canvas_->transform_handle_geometry(9),
          "Group in Shape mode shows the origin circle's rotate and move handles");
    check(notice && !notice->isVisible(), "Group in Shape mode shows no resize-rejection toast");
    capture(QStringLiteral("parent-shape-disabled"));
    editor_.tools.set_canvas_resize_mode(CanvasResizeMode::transform);
    sync_panels(); wait(25);
    check(canvas_->transform_handle_geometry(3) && !canvas_->transform_handle_geometry(4),
          "Group in Transform mode adds only the ring's uniform scale handle");
    const auto origin_world = [&](const Document& document) {
      const auto world = document.world_matrix(parent);
      const auto* transform = document.transform_of(parent);
      return world && transform ? std::optional{transform_point(*world, transform->origin)}
                                : std::nullopt;
    };
    // 9 = crosshair move, 8 = rotate, 3 = uniform scale on the ring (Transform mode).
    for (int gesture : {9, 8, 3}) {
      const auto perform = [&](bool cancel) {
        sync_panels(); wait(25);
        const auto handle = canvas_->transform_handle_geometry(gesture);
        if (!handle) {
          std::fprintf(stderr, "CANVAS-004 native: origin circle handle %d missing\n", gesture);
          check(false, "parent handle available");
          return;
        }
        const QPointF start = QPointF(handle->center());
        const QPointF delta = gesture == 8 ? QPointF(45, 12) : QPointF(33, 23);
        mouse(QEvent::MouseButtonPress, start);
        for (int i = 1; i <= 10; ++i) {
          QElapsedTimer timer; timer.start();
          mouse(QEvent::MouseMove, start + delta * (i / 10.0));
          QApplication::processEvents();
          sample_ms.push_back(timer.nsecsElapsed() / 1e6);
          // The origin circle opens its transaction once the drag passes its threshold.
          if (i == 10) check(editor_.session.transaction_active(), "parent gesture opens a transaction");
        }
        if (cancel) key(Qt::Key_Escape);
        mouse(QEvent::MouseButtonRelease, start + delta); wait(35);
      };
      const auto history = editor_.session.undo_size();
      perform(false);
      const auto after = editor_.session.document();
      const auto& initial = *parent_before.transform_of(parent);
      const auto& changed = *after.transform_of(parent);
      const bool edited = gesture == 9 ? changed.position != initial.position
          : gesture == 8 ? changed.rotation != initial.rotation
                         : changed.scale != initial.scale;
      if (!edited) {
        std::fprintf(stderr,
            "CANVAS-004 native: gesture %d left the Group unchanged (position %.3f,%.3f "
            "rotation %.3f scale %.3f,%.3f)\n",
            gesture, changed.position.x, changed.position.y, changed.rotation,
            changed.scale.x, changed.scale.y);
      }
      check(edited && editor_.session.selection().primary == parent, "gesture edits parent, not child");
      check(*after.find_primitive(first_child) == *parent_before.find_primitive(first_child) &&
            *after.find_primitive(second_child) == *parent_before.find_primitive(second_child),
            "parent transforms preserve authored children");
      if (gesture == 3) {
        check(std::abs(changed.scale.x * initial.scale.y - changed.scale.y * initial.scale.x) < 1e-9,
              "ring scale is uniform");
      }
      if (gesture != 9) {
        const auto fixed_before = origin_world(parent_before);
        const auto fixed_after = origin_world(after);
        check(fixed_before && fixed_after &&
              std::hypot(fixed_before->x - fixed_after->x, fixed_before->y - fixed_after->y) < 1e-6,
              "rotate and ring scale keep the Group origin fixed");
      }
      if (edited) {
        check(editor_.session.undo_size() == history + 1 && editor_.session.undo().ok &&
              editor_.session.document() == parent_before, "parent gesture one-step undo");
        check(editor_.session.redo().ok && editor_.session.document() == after && editor_.session.undo().ok,
              "parent gesture redo");
      }
      perform(true);
      check(editor_.session.document() == parent_before && !editor_.session.transaction_active(),
            "Escape restores parent gesture");
    }
    std::ranges::sort(sample_ms);
    if (!sample_ms.empty()) std::fprintf(stdout,"CANVAS-004 pointer dispatch p95 %.3f ms (%zu samples; not input-to-present)\n",
        sample_ms[static_cast<std::size_t>((sample_ms.size()-1)*.95)],sample_ms.size());
    std::fprintf(stdout,"CANVAS-004 native gestures: %s\n",passed?"pass":"fail"); std::fflush(stdout);
    if (passed && QApplication::arguments().contains(QStringLiteral("--keep-open"))) return;
    QApplication::exit(passed?0:1);
  }
