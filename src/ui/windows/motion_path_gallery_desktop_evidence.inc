    // Bounded production gallery evidence; no direct audition begin/tick/end calls.
    if (arguments.contains("--motion-path-gallery-evidence")) {
      constexpr std::size_t target = 3;
      const auto* track = editor_.session.document().find_base_animation_track(owners[target], kTransformPositionX);
      if (!check(track && editor_.timeline.select_timeline_key({track->id, track->keys.front().id}).ok,
          "gallery interval selection")) { QApplication::exit(1); return; }
      const auto track_id = track->id;
      check(editor_.timeline.set_preview_range(0, 300).ok && editor_.timeline.set_current_frame(40).ok &&
          editor_.motion.set_motion_path_range(MotionPathRange{0, 300}).ok, "gallery navigation setup");
      motion_panel_->setKeySide(MotionKeySide::outgoing);
      workspace_docks_->activatePanel(QStringLiteral("motion"));
      sync_panels(); canvas_->frame_selected(); wait(700);
      auto* tile = motion_panel_->findChild<QAbstractButton*>(QStringLiteral("motionPreset_elastic_out"));
      auto* cancel = motion_panel_->findChild<QPushButton*>(QStringLiteral("motionPresetCancel"));
      auto* live = motion_panel_->findChild<QCheckBox*>(QStringLiteral("motionLivePreview"));
      auto* scroll = motion_panel_->findChild<QScrollArea*>(QStringLiteral("motionPresetScroll"));
      if (!check(tile && cancel && live && scroll, "production gallery controls exist")) {
        QApplication::exit(1); return;
      }
      QJsonArray gestures, states;
      const auto click = [&](QWidget* widget) {
        if (!check(widget->isVisible() && widget->isEnabled(), "gallery pointer target visible and enabled"))
          return;
        const QPointF local(widget->rect().center());
        const auto global = widget->mapToGlobal(local);
        gestures.append(QJsonObject{{"target", widget->objectName()},
            {"global_x", global.x()}, {"global_y", global.y()}});
        QMouseEvent down(QEvent::MouseButtonPress, local, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, local, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(widget, &down); QApplication::sendEvent(widget, &up);
        wait(20);
      };
      // Pause any automatic panel-opening preview before establishing the baseline.
      click(cancel);
      const bool original_live = live->isChecked();
      { QSignalBlocker blocker(live); live->setChecked(true); }
      scroll->ensureWidgetVisible(tile); wait(100);
      const auto history = editor_.session.undo_size();
      const auto frame = editor_.timeline.current_frame();
      const auto playback = editor_.timeline.active_timeline(), preview = editor_.timeline.preview_timeline();
      const auto range = editor_.motion.motion_path_range();
      const auto keys = editor_.timeline.timeline_selection().keys;
      const auto& job = canvas_->motion_path_diagnostic_job();
      const auto settle = [&] {
        QElapsedTimer timer; timer.start();
        while (job.busy() && timer.elapsed() < 60000) wait(2);
        return check(!job.busy() && !job.failed() && job.paths().size() == owners.size() &&
            std::ranges::all_of(job.paths(), [](const auto& path) { return path && !path->limited; }),
            "gallery paths settle without limits");
      };
      const auto capture = [&](const QString& name) {
        check(DocumentCodec::encode(editor_.session.document()) == source && editor_.session.undo_size() == history &&
            !editor_.session.transaction_active(), "gallery snapshots preserve authored intent and history during preview");
        const auto* displayed = editor_.session.displayed_document().find_primitive(owners[target]);
        const auto* sampled = editor_.motion.animation_display_document().find_base_animation_track(track_id);
        const auto value = sampled ? sample_track(*sampled, editor_.timeline.current_frame()) : std::nullopt;
        check(displayed && value && std::holds_alternative<double>(*value) &&
            std::abs(displayed->transform.position.x - std::get<double>(*value)) < 1e-7,
            "gallery playback position agrees with sampled display track");
        states.append(QJsonObject{{"capture", name}, {"frame", editor_.timeline.current_frame()},
            {"audition_active", editor_.motion.motion_audition_active()},
            {"displayed_x", displayed ? displayed->transform.position.x : 0.0}});
        check(externally_composed_native_widget(*this).save(output + "/" + name + ".png"),
            "native gallery and viewport capture");
      };
      if (!settle()) { QApplication::exit(1); return; }
      const auto original_paths = job.paths();
      capture("gallery-before");
      click(tile);
      check(editor_.motion.motion_audition_active(), "gallery thumbnail click starts live audition");
      const auto* candidate = editor_.motion.animation_display_document().find_base_animation_track(track_id);
      const auto* procedure = candidate ? animation_arrival_profile(candidate->keys.front()) : nullptr;
      check(procedure && procedure->family == MotionFamily::elastic && procedure->direction == MotionDirection::out,
          "gallery click supplies Elastic Out candidate");
      if (settle()) {
        for (std::size_t i = 0; i < owners.size(); ++i)
          check(i == target ? job.paths()[i] != original_paths[i] : job.paths()[i] == original_paths[i],
              "gallery preview replaces only the affected trajectory");
        const auto retained = job.paths();
        capture("gallery-preview-first");
        const auto first_frame = editor_.timeline.current_frame();
        wait(700);
        check(editor_.motion.motion_audition_active() && editor_.timeline.current_frame() != first_frame &&
            !job.busy() && job.paths() == retained, "production gallery timer advances using retained paths");
        capture("gallery-preview-later");
      }
      click(cancel);
      check(!editor_.motion.motion_audition_active() && editor_.timeline.current_frame() == frame,
          "gallery Cancel restores the original playhead");
      if (settle()) {
        for (std::size_t i = 0; i < owners.size(); ++i)
          check(std::ranges::equal(job.paths()[i]->samples, original_paths[i]->samples,
              [](const MotionPathSample& a, const MotionPathSample& b) {
                return a.frame == b.frame && a.world == b.world && a.valid == b.valid &&
                    a.break_before == b.break_before && a.timing_dot == b.timing_dot && a.keys == b.keys;
              }),
              "gallery Cancel restores source trajectory samples");
        capture("gallery-cancelled");
      }
      check(DocumentCodec::encode(editor_.session.document()) == source && editor_.session.undo_size() == history &&
          !editor_.session.transaction_active() && editor_.timeline.active_timeline() == playback &&
          editor_.timeline.preview_timeline() == preview && editor_.motion.motion_path_range() == range &&
          editor_.session.selection().ordered == owners && editor_.timeline.timeline_selection().keys == keys,
          "gallery preview and Cancel preserve authored intent, history, ranges and selections");
      { QSignalBlocker blocker(live); live->setChecked(original_live); }
      QJsonObject report{{"passed", passed}, {"states", states}, {"gestures", gestures},
          {"target_owner", QString::fromStdString(owners[target].text())},
          {"input_method", "Qt mouse press/release on visible production gallery tile and Cancel; no OS injection"},
          {"playback_method", "Production gallery 16 ms timer; no direct audition begin/tick/end calls"},
          {"capture_method", "Native composed snapshots; not continuous input-to-present evidence"},
          {"performance_accepted", false}, {"memory_steady_state_accepted", false},
          {"window_width", width()}, {"window_height", height()}, {"dpr", devicePixelRatioF()},
          {"qt_build_cpu", QSysInfo::buildCpuArchitecture()}, {"kernel", QSysInfo::kernelVersion()}};
      QFile result(output + "/gallery-report.json");
      check(result.open(QIODevice::WriteOnly), "gallery report output");
      if (result.isOpen()) check(result.write(QJsonDocument(report).toJson()) > 0, "gallery report write");
      QApplication::exit(passed ? 0 : 1); return;
    }
