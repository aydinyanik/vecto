  void run_handle_symbols_smoke() {
    bool passed = true;
    QDir().mkpath(QStringLiteral("evidence/ui/UI-008"));
    const auto capture = [&](const QString& name) {
      editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::parameter_widgets);
      sync_panels(); canvas_->frame_item(*editor_.session.selection().primary);
      canvas_->setFocus(); activateWindow(); QApplication::processEvents();
      settle_compositor_for_capture();
      const auto image = externally_composed_native_widget(*this);
      const bool ok = !image.isNull() && image.save(QStringLiteral("evidence/ui/UI-008/native-") + name + QStringLiteral(".png"));
      if (!ok) std::fprintf(stderr,"UI-008 native %s capture unavailable\n",name.toUtf8().constData());
      passed &= ok;
    };
    passed &= editor_.session.new_document().ok && editor_.creation.create_rectangle().ok;
    if (passed) capture(QStringLiteral("rectangle"));
    passed &= editor_.session.new_document().ok && editor_.creation.create_star().ok;
    if (passed) capture(QStringLiteral("star"));
    passed &= editor_.session.new_document().ok && editor_.creation.create_grid().ok;
    if (passed) capture(QStringLiteral("grid"));
    std::fprintf(stdout,"UI-008 native handle symbols: %s\n",passed ? "pass" : "fail");
    std::fflush(stdout);
    if (passed && QApplication::arguments().contains(QStringLiteral("--keep-open"))) {
      setWindowTitle(QStringLiteral("Vecto — UI-008 handle preview")); return;
    }
    QApplication::exit(passed ? 0 : 1);
  }
