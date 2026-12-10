      // Screen readbacks belong only to this explicit visual regression. Compare
      // displayed viewport pixels with the renderer's authoritative GPU output,
      // excluding raster controls and antialiased scene edges.
      check(editor_.session.set_selection({owner}, owner).ok, "select resize damage fixture");
      canvas_->activate_move_tool(); editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets);
      sync_panels(); canvas_->fit_canvas();
      auto* dock = workspace_docks_->panel("objects");
      if (!check(dock != nullptr, "resize damage dock")) { QApplication::exit(1); return; }
      QWidget right_marker(this), bottom_marker(this);
      for (auto* marker : {&right_marker, &bottom_marker}) {
        marker->setStyleSheet("background:#FF00FF;");
        marker->setAttribute(Qt::WA_TransparentForMouseEvents);
      }
      QJsonArray damage_samples;
      for (int step = 0; step < 12; ++step) {
        const auto old_canvas = QRect(canvas_->mapTo(this, QPoint{}), canvas_->size());
        right_marker.setGeometry(old_canvas.right() + 1, old_canvas.top(), 256, old_canvas.height() + 256);
        bottom_marker.setGeometry(old_canvas.left(), old_canvas.bottom() + 1, old_canvas.width(), 256);
        right_marker.show(); bottom_marker.show(); right_marker.raise(); bottom_marker.raise();
        QElapsedTimer marker_paint; marker_paint.start();
        while (marker_paint.elapsed() < 30) { QApplication::processEvents(); QThread::msleep(1); }
        const int amount = step < 6 ? step : 11 - step;
        workspace_.timeline_height = 300 + amount * 36;
        workspace_docks_->resizeDocks({dock}, {340 + amount * 32}, Qt::Horizontal);
        apply_layout();
        QElapsedTimer displayed; displayed.start();
        while (displayed.elapsed() < 45) { QApplication::processEvents(); QThread::msleep(1); }
        check_alignment();
        const auto shown = screen()->grabWindow(canvas_->winId()).toImage().convertToFormat(QImage::Format_ARGB32);
        int leaked_panel_pixels{};
        for (int y = 0; y < shown.height(); ++y) {
          const auto* row = reinterpret_cast<const QRgb*>(shown.constScanLine(y));
          for (int x = 0; x < shown.width(); ++x)
            if (qRed(row[x]) > 220 && qBlue(row[x]) > 220 && qGreen(row[x]) < 32) ++leaked_panel_pixels;
        }
        if (!check(leaked_panel_pixels == 0, "exposed viewport never inherits raster panel pixels"))
          shown.save(output + QString("/damage-%1-exposed.png").arg(step));
        canvas_->enable_diagnostic_capture(true); canvas_->submit_scene();
        const auto frame = canvas_->consume_diagnostic_frame(); canvas_->enable_diagnostic_capture(false);
        QThread::msleep(40); // Let the submitted image reach scanout, without pumping an idle resize commit.
        const auto presented = screen()->grabWindow(canvas_->winId()).toImage().convertToFormat(QImage::Format_ARGB32);
        if (!check(frame && !shown.isNull() && !presented.isNull() && shown.size() == presented.size(),
            "capture viewport damage comparison")) continue;
        const QImage backing(frame->bgra_pixels.data(), frame->width, frame->height,
            frame->width * 4, QImage::Format_ARGB32);
        const QImage expected = backing.scaled(shown.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QRegion controls;
        const double dpr = canvas_->devicePixelRatioF();
        for (auto* child : canvas_->findChildren<QWidget*>()) {
          if (!child->isVisible() || child->isWindow() || !child->internalWinId()) continue;
          const auto point = child->mapTo(canvas_, QPoint{});
          controls |= QRect(qRound(point.x() * dpr), qRound(point.y() * dpr),
              qRound(child->width() * dpr), qRound(child->height() * dpr)).adjusted(-4, -4, 4, 4);
        }
        const auto white = [&](int x, int y) {
          const auto pixel = expected.pixel(x, y);
          return qRed(pixel) > 248 && qGreen(pixel) > 248 && qBlue(pixel) > 248;
        };
        int checked{}, damaged{};
        for (int y = 3; y + 3 < expected.height(); ++y) {
          const auto* actual = reinterpret_cast<const QRgb*>(presented.constScanLine(y));
          for (int x = 3; x + 3 < expected.width(); ++x) {
            if (controls.contains(QPoint(x, y)) || !white(x, y) || !white(x - 3, y) ||
                !white(x + 3, y) || !white(x, y - 3) || !white(x, y + 3)) continue;
            ++checked;
            if (std::min({qRed(actual[x]), qGreen(actual[x]), qBlue(actual[x])}) < 180) ++damaged;
          }
        }
        damage_samples.append(QJsonObject{{"step", step}, {"checked_pixels", checked},
            {"damaged_pixels", damaged}, {"leaked_panel_pixels", leaked_panel_pixels}});
        check(checked > 10000, "viewport damage comparison samples the artboard interior");
        if (!check(damaged <= 100, "panel resize never copies raster panel pixels into the viewport")) {
          check(presented.save(output + QString("/damage-%1-screen.png").arg(step)), "save viewport corruption evidence");
          check(expected.save(output + QString("/damage-%1-gpu.png").arg(step)), "save clean GPU reference");
        }
        right_marker.hide(); bottom_marker.hide();
      }
      QFile evidence(output + "/panel-damage.json");
      check(evidence.open(QIODevice::WriteOnly) && evidence.write(QJsonDocument(damage_samples).toJson()) > 0,
          "write panel damage measurements");
