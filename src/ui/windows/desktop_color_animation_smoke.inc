  void run_color_animation_smoke(const QString& output) {
    QDir().mkpath(output);
    QStringList failures;
    const auto check = [&](bool ok, const char* message) {
      if (!ok) failures.push_back(QString::fromUtf8(message));
      return ok;
    };
    const auto finish = [&] {
      QFile result(output + "/native-result.txt");
      if (result.open(QIODevice::WriteOnly)) result.write(failures.isEmpty()
          ? QByteArray("pass\n") : failures.join(u'\n').toUtf8());
      QApplication::exit(failures.isEmpty() ? 0 : 2);
    };
    if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
        editor_.properties.set_properties({{std::string(vecto::core::kBaseFillColor),vecto::core::Color{255,0,0,255}}}).ok,
        "red Fill fixture")) { finish(); return; }
    const auto owner = *editor_.session.selection().primary;
    workspace_.animation_mode = true; workspace_.timeline_expanded = false;
    resize(1280,720); sync_panels(); canvas_->submit_scene(); canvas_->frame_selected();
    raise(); activateWindow();
    const auto native = reinterpret_cast<HWND>(winId());
    SetForegroundWindow(native); settle_compositor_for_capture();
    if (!check(GetForegroundWindow() == native && quick_fields_->fill_color_key()->isVisible(),
               "foreground preview and visible Fill key")) { finish(); return; }
    const auto local = quick_fields_->fill_color_key()->mapTo(this,quick_fields_->fill_color_key()->rect().center());
    POINT origin{}; ClientToScreen(native,&origin);
    check(send_real_mouse_move(QPoint(origin.x+qRound(local.x()*devicePixelRatioF()),
        origin.y+qRound(local.y()*devicePixelRatioF()))),"native key pointer move");
    drain_native_input();
    if (!check(QApplication::widgetAt(QCursor::pos()) == quick_fields_->fill_color_key(),"pointer hits Fill key")) {
      finish(); return;
    }
    check(send_real_mouse_button(true),"native key press"); drain_native_input();
    check(send_real_mouse_button(false),"native key release"); drain_native_input();
    if (!check(editor_.session.document().find_base_animation_track(owner,vecto::core::kBaseFillColor) != nullptr,
               "native Fill key creates color track")) { finish(); return; }
    check(editor_.timeline.set_current_frame(20).ok && editor_.properties.set_properties({
        {std::string(vecto::core::kBaseFillColor),vecto::core::Color{0,0,255,255}}}).ok,
        "tracked blue endpoint edit");
    const auto intent = editor_.session.document();
    check(editor_.timeline.set_current_frame(10).ok,"midpoint scrub"); sync_panels(); canvas_->submit_scene();
    check(vecto::core::animation_oklch(quick_fields_->fill()->color()).chroma > .25,"toolbar shows chromatic midpoint");
    check(editor_.session.document() == intent,"scrub never bakes sampled color");
    settle_compositor_for_capture();
    check(externally_composed_native_widget(*this).save(output + "/native-red-blue-midpoint.png"),
          "native composed color capture");
    QFile fixture(output + "/red-blue-keyed.vecto");
    if (check(fixture.open(QIODevice::WriteOnly),"keyed fixture file"))
      fixture.write(QByteArray::fromStdString(vecto::core::DocumentCodec::encode(editor_.session.document())));
    finish();
  }
