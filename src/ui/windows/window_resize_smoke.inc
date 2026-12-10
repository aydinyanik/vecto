      // Exercise real X11 pointer input, independently of the GUI thread. A
      // synchronous resize()/processEvents() loop cannot expose pointer backlog.
#ifdef __linux__
      // Keep the tested corner on-screen even after the desktop has cascaded
      // several large application windows. XTest clamps off-screen pointers.
      move(screen()->availableGeometry().topLeft() + QPoint(20, 20));
      raise(); activateWindow();
      QElapsedTimer positioned; positioned.start();
      while (positioned.elapsed() < 150) { QApplication::processEvents(); QThread::msleep(1); }
      QProcess geometry;
      geometry.start("xdotool", {"getwindowgeometry", "--shell", QString::number(winId())});
      if (!check(geometry.waitForFinished(2000) && geometry.exitCode() == 0, "read native window geometry")) {
        QApplication::exit(1); return;
      }
      QMap<QByteArray, int> native_bounds;
      for (const auto& line : geometry.readAllStandardOutput().split('\n')) {
        const auto pair = line.split('=');
        if (pair.size() == 2) native_bounds.insert(pair[0], pair[1].toInt());
      }
      if (!check(native_bounds.value("WIDTH") > 0 && native_bounds.value("HEIGHT") > 0, "native resize extent")) {
        QApplication::exit(1); return;
      }
      const QPoint original_pointer = QCursor::pos();
      const QSize original_size = size();
      const int x = native_bounds.value("WIDTH") - 3;
      const int y = native_bounds.value("HEIGHT") - 3;
      QStringList input{"windowactivate", "--sync", QString::number(winId()),
          "windowraise", QString::number(winId()),
          "mousemove", "--sync", "--window", QString::number(winId()), QString::number(x), QString::number(y),
          "mousedown", "--window", "0", "1", "sleep", "0.1"};
      for (int i = 1; i <= 120; ++i) {
        const int dx = i <= 60 ? -i * 3 : -180 + (i - 60) * 4;
        const int dy = i <= 60 ? -i * 2 : -120 + (i - 60) * 3;
        input << "mousemove" << "--window" << QString::number(winId())
              << QString::number(x + dx) << QString::number(y + dy) << "sleep" << "0.008";
      }
      input << "mouseup" << "--window" << "0" << "1";
      std::vector<double> frame_times;
      QElapsedTimer clock; clock.start();
      auto observer = std::move(canvas_->motion_path_present_observer);
      QSize last_frame_size = size();
      canvas_->motion_path_present_observer = [&](auto, const auto&) {
        frame_times.push_back(clock.nsecsElapsed() / 1e6);
        if (size() != last_frame_size) {
          const auto session = editor_.timeline.playback_session();
          check(session && session->view.empty(), "live resize suspends per-size playback cache filling");
          last_frame_size = size();
        }
      };
      const auto before = canvas_->metrics();
      QProcess pointer;
      pointer.start("xdotool", input);
      while (pointer.state() != QProcess::NotRunning && clock.elapsed() < 15000) {
        QApplication::processEvents(); QThread::msleep(1);
      }
      const double input_done = clock.nsecsElapsed() / 1e6;
      if (pointer.state() != QProcess::NotRunning) {
        pointer.kill(); pointer.waitForFinished(1000);
        QProcess::execute("xdotool", {"mouseup", "1"});
      }
      check(pointer.exitStatus() == QProcess::NormalExit && pointer.exitCode() == 0,
          "native pointer resize completes without an input backlog");
      QElapsedTimer settle; settle.start();
      while (settle.elapsed() < 250) { QApplication::processEvents(); QThread::msleep(1); }
      canvas_->motion_path_present_observer = std::move(observer);
      QCursor::setPos(original_pointer);
      check_alignment();
      const int delta = qRound(60 / devicePixelRatioF());
      check(std::abs(width() - original_size.width() - delta) <= 1 &&
          std::abs(height() - original_size.height() - delta) <= 1,
          "window edge release applies the final pointer position");
      check(canvas_->metrics().frames_presented > before.frames_presented + 2,
          "native window resize presents continuously");
      std::vector<double> gaps;
      for (std::size_t i = 1; i < frame_times.size(); ++i)
        if (frame_times[i] <= input_done) gaps.push_back(frame_times[i] - frame_times[i - 1]);
      std::sort(gaps.begin(), gaps.end());
      QJsonObject result{{"pointer_samples", 120}, {"input_ms", input_done},
          {"playback_cache", "full_frames"},
          {"native_x", native_bounds.value("X")}, {"native_y", native_bounds.value("Y")},
          {"native_width", native_bounds.value("WIDTH")}, {"native_height", native_bounds.value("HEIGHT")},
          {"original_width", original_size.width()}, {"original_height", original_size.height()},
          {"final_width", width()}, {"final_height", height()}, {"device_scale", devicePixelRatioF()},
          {"presented_frames", qint64(canvas_->metrics().frames_presented - before.frames_presented)},
          {"resize_commits", qint64(canvas_->metrics().resize_commits - before.resize_commits)}};
      if (!gaps.empty()) {
        result.insert("median_frame_gap_ms", gaps[gaps.size() / 2]);
        result.insert("p95_frame_gap_ms", gaps[gaps.size() * 95 / 100]);
        result.insert("max_frame_gap_ms", gaps.back());
      }
      QFile results(output + "/window-edge.json");
      check(results.open(QIODevice::WriteOnly) && results.write(QJsonDocument(result).toJson()) > 0,
          "write native window-edge timings");
      capture("window-edge-viewer.png", true);
      check(screen()->grabWindow(winId()).save(output + "/window-edge-desktop.png"), "capture native window-edge result");
#else
      check(false, "native window-edge performance fixture requires Linux/X11");
#endif
