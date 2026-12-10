    // Opt-in, bounded gesture evidence using the stress document and production UI.
    if (arguments.contains("--motion-path-range-evidence")) {
      auto* overview = dynamic_cast<TimelineOverview*>(
          timeline_->transport()->findChild<QWidget*>(QStringLiteral("timelineOverview")));
      if (!check(overview != nullptr, "production mini-timebar exists")) {
        QApplication::exit(1); return;
      }
      check(editor_.timeline.set_preview_range(0, 1000).ok && editor_.timeline.set_current_frame(120).ok,
          "range evidence navigation setup");
      sync_panels(); canvas_->frame_selected(); wait(700);
      const auto history = editor_.session.undo_size();
      const auto playback = editor_.timeline.active_timeline(), preview = editor_.timeline.preview_timeline();
      const auto& range_job = canvas_->motion_path_diagnostic_job();
      const auto settle_range = [&] {
        QElapsedTimer timer; timer.start();
        while (range_job.busy() && timer.elapsed() < 60000) wait(2);
        return check(!range_job.busy() && !range_job.failed() &&
            range_job.paths().size() == owners.size() &&
            std::ranges::all_of(range_job.paths(), [](const auto& path) {
              return path && !path->limited;
            }), "range evidence paths settle without sampling limits");
      };
      const auto same_range = [](MotionPathRange range, double first, double last) {
        return std::abs(range.first - first) < 1e-7 && std::abs(range.last - last) < 1e-7;
      };
      const auto explicit_range = [&] {
        const auto range = editor_.motion.motion_path_range();
        return range && same_range(*range, 25, 240);
      };
      QJsonArray gestures, states;
      const auto mouse = [&](QEvent::Type type, double frame, double y,
          Qt::MouseButton button, Qt::MouseButtons buttons) {
        const QPointF local(overview->frameX(frame), y);
        const auto global = overview->mapToGlobal(local);
        gestures.append(QJsonObject{{"event", static_cast<int>(type)}, {"frame", frame},
            {"local_x", local.x()}, {"local_y", local.y()},
            {"global_x", global.x()}, {"global_y", global.y()}});
        QMouseEvent event(type, local, global, button, buttons, Qt::NoModifier);
        QApplication::sendEvent(overview, &event);
        wait(20);
      };
      const auto capture = [&](const QString& name) {
        if (!settle_range()) return;
        wait(700);
        QJsonArray paths;
        for (const auto& path : range_job.paths()) {
          int dots = 0, visible_dots = 0;
          for (const auto& sample : path->samples) if (sample.valid && sample.timing_dot) {
            ++dots;
            if (canvas_->rect().contains(canvas_->view_point_for_world(sample.world).toPoint()))
              ++visible_dots;
          }
          paths.append(QJsonObject{{"owner", QString::fromStdString(path->owner.text())},
              {"first", path->range.first}, {"last", path->range.last},
              {"cadence_frames", path->cadence}, {"timing_dot_samples", dots},
              {"in_view_dot_samples", visible_dots}});
        }
        states.append(QJsonObject{{"capture", name}, {"frame", editor_.timeline.current_frame()},
            {"explicit_range", editor_.motion.motion_path_range().has_value()}, {"paths", paths}});
        check(externally_composed_native_widget(*this).save(output + "/" + name + ".png"),
            "native range evidence capture");
      };
      overview->setFocus(Qt::OtherFocusReason);
      check(!editor_.motion.motion_path_range(), "range evidence starts automatic");
      mouse(QEvent::MouseButtonPress, 25, 40, Qt::LeftButton, Qt::LeftButton);
      mouse(QEvent::MouseMove, 240, 40, Qt::NoButton, Qt::LeftButton);
      check(explicit_range(), "marquee publishes exact range before release");
      capture("range-drag-live");
      mouse(QEvent::MouseButtonRelease, 240, 40, Qt::LeftButton, Qt::NoButton);
      check(explicit_range() && !editor_.timeline.timeline_selection().keys.empty(),
          "marquee release preserves range and selects keys");
      if (settle_range()) for (const auto& path : range_job.paths())
        check(same_range(path->range, 25, 240), "explicit bounds apply to all six owners");
      capture("range-selected");
      const auto retained = range_job.paths();
      mouse(QEvent::MouseButtonPress, 120, 10, Qt::LeftButton, Qt::LeftButton);
      mouse(QEvent::MouseMove, 180, 10, Qt::NoButton, Qt::LeftButton);
      check(editor_.timeline.current_frame() == 180 && explicit_range(), "live scrub retains selected range");
      capture("range-scrub-live");
      mouse(QEvent::MouseButtonRelease, 180, 10, Qt::LeftButton, Qt::NoButton);
      check(editor_.timeline.current_frame() == 180 && explicit_range() && range_job.paths() == retained,
          "scrub retains exact range and trajectory identities");
      // An empty lower-strip click clears both selected keys and the display range.
      mouse(QEvent::MouseButtonPress, 875, 40, Qt::LeftButton, Qt::LeftButton);
      mouse(QEvent::MouseButtonRelease, 875, 40, Qt::LeftButton, Qt::NoButton);
      check(!editor_.motion.motion_path_range() && editor_.timeline.timeline_selection().keys.empty(),
          "empty lower click restores automatic range");
      if (settle_range()) for (std::size_t i = 0; i < owners.size(); ++i) {
        const auto found = std::ranges::find_if(range_job.paths(), [&](const auto& path) {
          return path->owner == owners[i];
        });
        check(found != range_job.paths().end() &&
            same_range((*found)->range, 0, i % 2 ? 300 : 5000),
            "automatic sparse/dense bounds include parent keys independently");
      }
      capture("range-cleared-auto");
      check(DocumentCodec::encode(editor_.session.document()) == source && editor_.session.undo_size() == history &&
          !editor_.session.transaction_active() && editor_.timeline.active_timeline() == playback &&
          editor_.timeline.preview_timeline() == preview && editor_.session.selection().ordered == owners,
          "range gestures preserve authored intent, history, playback, preview and object selection");
      QJsonObject report{{"passed", passed}, {"states", states}, {"gestures", gestures},
          {"input_method", "Qt mouse events dispatched to the production mini-timebar; not OS input injection"},
          {"capture_method", "externally composed native production window, outside measurements"},
          {"performance_accepted", false}, {"memory_steady_state_accepted", false},
          {"window_width", width()}, {"window_height", height()}, {"dpr", devicePixelRatioF()},
          {"qt_build_cpu", QSysInfo::buildCpuArchitecture()}, {"kernel", QSysInfo::kernelVersion()}};
      QFile result(output + "/range-report.json");
      check(result.open(QIODevice::WriteOnly), "range evidence report output");
      if (result.isOpen()) check(result.write(QJsonDocument(report).toJson()) > 0,
          "range evidence report write");
      QApplication::exit(passed ? 0 : 1); return;
    }
