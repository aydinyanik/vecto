    // ANIM-019: exercise the actual browser, graph controls and evaluated canvas
    // in the production window; retain a separate evidence contract/location.
    if (!editor_.session.new_document().ok || !editor_.creation.create_rectangle().ok) {
      finish(false, "elastic native fixture failed"); return;
    }
    const auto motion_owner = *editor_.session.selection().primary;
    if (!editor_.timeline.set_auto_key(true).ok ||
        !editor_.properties.set_properties({{std::string(kTransformPositionX), 300.0}}).ok ||
        !editor_.timeline.set_current_frame(30).ok ||
        !editor_.properties.set_properties({{std::string(kTransformPositionX), 800.0}}).ok ||
        !editor_.timeline.set_auto_key(false).ok) {
      finish(false, "elastic native keys failed"); return;
    }
    const auto* motion_track = editor_.session.document().find_base_animation_track(motion_owner, kTransformPositionX);
    const TrackKeyRef motion_a{motion_track->id, motion_track->keys.front().id};
    const TrackKeyRef motion_b{motion_track->id, motion_track->keys.back().id};
    if (!editor_.timeline.select_timeline_keys({motion_a, motion_b}).ok) {
      finish(false, "elastic native selection failed"); return;
    }
    workspace_.timeline_height = 430;
    sync_panels(); apply_layout(); graph->frameAll(); QApplication::processEvents();
    auto* presets = timeline_->findChild<QPushButton*>(QStringLiteral("fcurveMotionPresets"));
    const auto activate = [](QWidget* widget) {
      if (!widget) return;
      const auto point = QPointF(widget->rect().center());
      QMouseEvent down(QEvent::MouseButtonPress, point, widget->mapToGlobal(point), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QMouseEvent up(QEvent::MouseButtonRelease, point, widget->mapToGlobal(point), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(widget, &down); QApplication::sendEvent(widget, &up);
      QApplication::processEvents();
    };
    if (!presets || !presets->isEnabled()) { finish(false, "elastic native browser disabled"); return; }
    activate(presets);
    auto* picker = motion_panel_->findChild<QWidget*>(QStringLiteral("motionPresetPicker"));
    auto* elastic = motion_panel_->findChild<QAbstractButton*>(QStringLiteral("motionPreset_elastic_out"));
    auto* apply = motion_panel_->findChild<QPushButton*>(QStringLiteral("motionPresetApply"));
    if (!picker || !picker->isVisible() || !elastic || !apply) {
      finish(false, "elastic native browser missing"); return;
    }
    activate(elastic); activate(apply);
    graph->frameAll(); QApplication::processEvents();
    motion_track = editor_.session.document().find_base_animation_track(motion_a.track);
    if (!motion_track || !animation_arrival_profile(motion_track->keys.front()) ||
        !elastic_return_crossing(*animation_arrival_profile(motion_track->keys.front())) ||
        std::get<double>(*sample_track(*motion_track, 30)) != 800 ||
        std::get<double>(*sample_track(*motion_track, 33)) >= 800) {
      finish(false, "elastic native return crossing missing"); return;
    }
    const auto motion_baseline = editor_.session.document();
    const auto peak_point = graph->graphPoint(18, 1025);
    mouse(QEvent::MouseButtonPress, peak_point, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, peak_point + QPointF(12, -12), Qt::NoButton, Qt::LeftButton);
    QApplication::sendEvent(graph, &escape);
    mouse(QEvent::MouseButtonRelease, peak_point + QPointF(12, -12), Qt::LeftButton, Qt::NoButton);
    if (editor_.session.document() != motion_baseline || editor_.session.transaction_active()) {
      finish(false, "elastic native peak cancel failed"); return;
    }
    const auto tail_point = graph->graphPoint(105, 800) + QPointF(10, 0);
    mouse(QEvent::MouseButtonPress, tail_point, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, tail_point - QPointF(25, 0), Qt::NoButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, tail_point - QPointF(25, 0), Qt::LeftButton, Qt::NoButton);
    motion_track = editor_.session.document().find_base_animation_track(motion_a.track);
    if (animation_tail_end(*motion_track, 0) >= 105 || motion_track->keys.size() != 2) {
      finish(false, "elastic native tail gesture failed"); return;
    }
    if (!editor_.timeline.set_current_frame(33).ok) { finish(false, "elastic native tail scrubbing failed"); return; }
    const auto* displayed = editor_.session.displayed_document().find_primitive(motion_owner);
    if (!displayed || std::abs(displayed->transform.position.x -
        std::get<double>(*sample_track(*motion_track, 33))) > 1e-7) {
      finish(false, "elastic tail did not reach evaluated canvas intent"); return;
    }
    canvas_->submit_scene(); sync_panels(); graph->frameAll(); QApplication::processEvents();
    const auto motion_output = QDir(output).filePath(QStringLiteral("../../anim-019/return-crossing/native"));
    if (!QDir().mkpath(motion_output) || !timeline_->transport()->grab().save(motion_output + QStringLiteral("/timeline.png")) ||
        !grab().save(motion_output + QStringLiteral("/window.png"))) {
      finish(false, "elastic native capture failed"); return;
    }
