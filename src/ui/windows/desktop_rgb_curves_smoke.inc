  void run_rgb_curves_smoke(const QString& output) {
    using namespace vecto::core;
    QStringList failures;
    const auto check = [&](bool ok, const char* label) {
      if (!ok) { failures.push_back(QString::fromUtf8(label));
        std::fprintf(stderr, "FX-010 native: %s\n", label); }
      return ok;
    };
    const auto finish = [&] {
      // Always release injected input, including on a failed precondition.
      (void)send_real_mouse_button(false);
      if (editor_.effects.effect_compare_token()) editor_.effects.end_effect_compare(editor_.effects.effect_compare_token());
      if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
      QFile result(output + "/native-result.txt");
      const auto text = failures.isEmpty() ? QByteArray("pass\n") : failures.join(u'\n').toUtf8();
      check(result.open(QIODevice::WriteOnly) && result.write(text) == text.size(), "write result");
      QApplication::exit(failures.isEmpty() ? 0 : 2);
    };
    if (!check(QDir().mkpath(output), "create output directory")) { finish(); return; }
    // Fixed artwork/transfer values; generated document and point IDs are saved in the fixture.
    if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
        editor_.properties.set_properties({{std::string(kPrimitiveWidth), 600.0},
                                {std::string(kPrimitiveHeight), 400.0}}).ok,
        "create colored artwork")) { finish(); return; }
    const auto owner = *editor_.session.selection().primary;
    const AppearanceEntrySelection fill{{AppearanceOwnerKind::base, owner},
        editor_.session.document().appearance.appearance_of(owner)->base_entries.front().id};
    if (!check(editor_.appearance.set_fill_material_type({fill}, FillMaterialType::linear_gradient).ok,
               "create gradient")) { finish(); return; }
    const auto stops = editor_.session.document().appearance.appearance_entries(fill.target)->front().material.stops;
    if (!check(stops.size() >= 2 &&
        editor_.appearance.set_gradient_stop_color(fill, stops.front().id, Color{230, 65, 35, 255}).ok &&
        editor_.appearance.set_gradient_stop_color(fill, stops.back().id, Color{30, 120, 235, 255}).ok &&
        editor_.effects.add_effect(owner, EffectType::curves).ok, "gradient and Curves fixture")) {
      finish(); return;
    }
    const auto effect = *editor_.session.selected_effect();
    const auto curves = [&]() -> const EffectEntry& {
      const auto& entries = *editor_.session.document().effects.effect_entries(effect.definition, effect.effect);
      return *std::ranges::find(entries, effect.effect, &EffectEntry::id);
    };
    for (std::size_t channel = 0; channel < 4; ++channel) {
      auto points = curves().curves.channels[channel];
      const double value = std::array<double, 4>{0.55, 0.72, 0.38, 0.60}[channel];
      points.insert(points.begin() + 1, {make_uuid_v7(), 0.5, value, {-0.16, -0.12}, {0.16, 0.12}});
      if (!check(editor_.effects.set_effect_properties({effect}, {.curve_channel = EffectCurveProperties{
          .channel = static_cast<EffectColorChannel>(channel), .source_effect = effect.effect,
          .points = points}}).ok, "seed channel profile")) { finish(); return; }
    }
    workspace_ = vecto::application::default_workspace();
    workspace_.right_dock_width = 510;
    workspace_.object_manager_height = 150;
    workspace_.right_dock_collapsed = false;
    workspace_.active_panel = vecto::application::Panel::attributes;
    workspace_.object_manager_tab_active = false;
    resize(1440, 900); move(20, 20); apply_layout(); sync_panels();
    for (int i = 0; i < attributes_panel_->tabs()->count(); ++i)
      if (attributes_panel_->tabs()->tabText(i) == QStringLiteral("Appearance")) attributes_panel_->tabs()->setCurrentIndex(i);
    attributes_panel_->appearance_attributes()->refresh(); canvas_->submit_scene(); canvas_->frame_selected();
    canvas_->set_zoom_scale(canvas_->zoom_scale() * 0.70);
    raise(); activateWindow(); SetForegroundWindow(reinterpret_cast<HWND>(winId()));
    settle_compositor_for_capture();
    const auto widget = [&](const char* name) -> QWidget* {
      for (auto* candidate : findChildren<QWidget*>(QString::fromLatin1(name)))
        if (candidate->isVisible()) return candidate;
      return nullptr;
    };
    const auto graph = [&]() { return static_cast<SplineProfileEditor*>(widget("EffectCurvesEditor")); };
    // QWidget coordinates are logical; SendInput takes physical virtual-desktop pixels.
    const auto point_at = [&](QWidget* target, QPoint local) {
      auto* window = target->window();
      POINT origin{};
      ClientToScreen(reinterpret_cast<HWND>(window->winId()), &origin);
      const auto in_window = target->mapTo(window, local);
      const auto scale = window->devicePixelRatioF();
      return QPoint(origin.x + qRound(in_window.x() * scale), origin.y + qRound(in_window.y() * scale));
    };
    const auto hover = [&](QWidget* target, QPoint local) {
      if (!check(target && target->isVisible() && target->isEnabled(), "visible enabled input target")) return false;
      if (!check(send_real_mouse_move(point_at(target, local)), "native pointer move")) return false;
      drain_native_input();
      auto* hit = QApplication::widgetAt(QCursor::pos());
      if (!hit || (hit != target && !target->isAncestorOf(hit))) {
        failures.push_back(QStringLiteral("pointer target=%1 hit=%2 cursor=%3,%4")
            .arg(target->objectName(), hit ? hit->objectName() : QStringLiteral("none"))
            .arg(QCursor::pos().x()).arg(QCursor::pos().y()));
        externally_composed_native_widget(*this).save(output + "/native-input-failure.png");
      }
      return check(hit && (hit == target || target->isAncestorOf(hit)), "native pointer hits intended control");
    };
    const auto click = [&](QWidget* target, QPoint local) {
      if (!hover(target, local)) return false;
      const bool down = send_real_mouse_button(true); drain_native_input();
      const bool up = send_real_mouse_button(false); drain_native_input();
      return check(down && up, "native click");
    };
    const auto key = [&](WORD code, bool down) {
      INPUT input{}; input.type = INPUT_KEYBOARD; input.ki.wVk = code;
      input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
      const bool sent = SendInput(1, &input, sizeof(input)) == 1;
      drain_native_input(); return check(sent, "native keyboard input");
    };
    const auto tap = [&](WORD code) { const bool down = key(code, true); return key(code, false) && down; };
    const auto capture = [&](const char* name) {
      QToolTip::hideText(); settle_compositor_for_capture();
      // External composition includes Ganesh and owned tool windows. No timing region includes capture/I/O.
      check(externally_composed_native_widget(*this).save(output + '/' + QString::fromLatin1(name)),
            "save composed shell capture");
    };
    auto* channels = qobject_cast<QTabBar*>(widget("EffectCurvesChannel"));
    if (!check(channels && graph() && GetForegroundWindow() == reinterpret_cast<HWND>(winId()) &&
        screen()->availableGeometry().contains(frameGeometry()),
        "production Curves inspector visible in foreground and shell fits screen")) { finish(); return; }
    const auto baseline = editor_.session.document();
    const auto undo = editor_.session.undo_size(), redo = editor_.session.redo_size();
    const bool dirty = editor_.session.dirty();
    const auto unchanged = [&] {
      return editor_.session.document() == baseline && editor_.session.undo_size() == undo &&
          editor_.session.redo_size() == redo && editor_.session.dirty() == dirty && !editor_.session.transaction_active();
    };
    if (!click(channels, channels->tabRect(1).center())) { finish(); return; }
    tap(VK_RIGHT); tap(VK_LEFT);
    check(channels->currentIndex() == 1 && unchanged(), "pointer/keyboard channel navigation is history-free");
    auto* curve = graph();
    if (!check(curve != nullptr, "Red graph available")) { finish(); return; }
    // An inactive Green anchor must not select/edit that reference or switch channel.
    const auto plot = curve->plotRect();
    const QPoint inactive(qRound(plot.left() + plot.width() * 0.5),
                          qRound(plot.bottom() - plot.height() * 0.38));
    click(curve, inactive);
    check(channels->currentIndex() == 1 && unchanged(), "inactive reference click is not an edit");
    tap(VK_HOME); tap(VK_NEXT);
    check(graph() && graph()->selected_point_ids() == std::vector<Uuid>{curves().curves.channels[1][1].id}
        && unchanged(), "native keyboard traverses to interior Red point without history");
    auto* input = widget("EffectCurvesInput");
    auto* output_field = widget("EffectCurvesOutput");
    if (!check(input && output_field && input->isEnabled() && output_field->isEnabled() &&
        input->property("scrubbableNumeric").toBool() && output_field->property("scrubbableNumeric").toBool(),
        "both numeric companions use authored scrub controls")) { finish(); return; }
    capture("native-compact.png");
    if (!click(output_field, output_field->rect().center())) { finish(); return; }
    const auto output_text = output_field->locale().toString(0.65, 'f', 2).toStdU16String();
    check(send_real_control_a() && send_real_unicode(output_text), "type numeric Output");
    drain_native_input(); tap(VK_RETURN);
    if (!check(std::abs(curves().curves.channels[1][1].value - 0.65) < 1e-9 &&
        editor_.session.undo_size() == undo + 1 && !editor_.session.transaction_active(), "numeric edit commits once")) {
      finish(); return;
    }
    for (std::size_t channel : {0u, 2u, 3u}) {
      const auto* entries = baseline.effects.effect_entries(effect.definition, effect.effect);
      const auto& before = *std::ranges::find(*entries, effect.effect, &EffectEntry::id);
      check(curves().curves.channels[channel] == before.curves.channels[channel], "numeric edit preserves other channels");
    }
    // Move focus away from the text buffer before exercising document history shortcuts.
    curve = graph();
    if (!check(curve != nullptr, "graph after numeric commit")) { finish(); return; }
    click(curve, QPoint(6, 6));
    key(VK_CONTROL, true); tap('Z'); key(VK_CONTROL, false);
    check(editor_.session.document() == baseline && editor_.session.undo_size() == undo, "native Undo restores numeric edit");
    key(VK_CONTROL, true); key(VK_SHIFT, true); tap('Z'); key(VK_SHIFT, false); key(VK_CONTROL, false);
    check(std::abs(curves().curves.channels[1][1].value - 0.65) < 1e-9 &&
        editor_.session.undo_size() == undo + 1, "native Redo restores numeric edit");
    const auto edited = editor_.session.document();
    const auto edited_undo = editor_.session.undo_size(), edited_redo = editor_.session.redo_size();
    const auto edit_unchanged = [&] {
      return editor_.session.document() == edited && editor_.session.undo_size() == edited_undo &&
          editor_.session.redo_size() == edited_redo && editor_.session.dirty() == dirty && !editor_.session.transaction_active();
    };
    auto* expand = widget("ExpandCurvesEditor");
    QPointer<QWidget> same_graph = graph();
    if (!expand || !click(expand, expand->rect().center())) { check(false, "Expand available"); finish(); return; }
    auto* expanded = widget("ExpandedCurvesWindow");
    if (!check(expanded && same_graph && graph() == same_graph.data() && graph()->window() == expanded &&
        edit_unchanged(), "Expand moves same graph without history")) { finish(); return; }
    expanded->resize(720, 620);
    expanded->move(mapToGlobal(QPoint(width() - expanded->width() - 30, 130)));
    settle_compositor_for_capture();
    capture("native-expanded.png");
    curve = graph();
    const auto expanded_plot = curve->plotRect();
    const QPoint anchor(qRound(expanded_plot.left() + expanded_plot.width() * 0.5),
                        qRound(expanded_plot.bottom() - expanded_plot.height() * 0.65));
    if (!hover(curve, anchor)) { finish(); return; }
    check(send_real_mouse_button(true), "start graph drag"); drain_native_input();
    for (int delta : {8, 16, 24}) {
      check(send_real_mouse_move(point_at(curve, anchor + QPoint(0, -delta))), "graph drag sample");
      drain_native_input();
    }
    check(editor_.session.transaction_active() && editor_.session.document() != edited && editor_.session.undo_size() == edited_undo,
          "expanded graph previews within one transaction");
    tap(VK_ESCAPE); check(send_real_mouse_button(false), "release canceled drag"); drain_native_input();
    check(expanded->isVisible() && edit_unchanged(), "Escape cancels graph drag before docking");
    auto* compare = static_cast<HoldCompareButton*>(widget("EffectCurvesCompare"));
    if (!compare || !hover(compare, compare->rect().center())) { check(false, "Compare available"); finish(); return; }
    QToolTip::hideText(); settle_compositor_for_capture();
    // Only compare the uncovered left canvas; the tool window's pressed/focus chrome is not artwork.
    const QRect artwork_region(0, 0, canvas_->width() / 2, canvas_->height());
    const auto corrected_pixels = externally_composed_canvas_region(*canvas_, artwork_region);
    check(send_real_mouse_button(true), "hold Compare pointer"); drain_native_input();
    check(compare->previewActive() && editor_.effects.effect_compare_token() != 0 && edit_unchanged(),
          "Compare pointer hold is disposable and history-free");
    capture("native-compare-held.png");
    const auto bypass_pixels = externally_composed_canvas_region(*canvas_, artwork_region);
    check(!corrected_pixels.isNull() && !bypass_pixels.isNull() && corrected_pixels != bypass_pixels,
          "Compare changes externally composed artwork pixels");
    check(send_real_mouse_button(false), "release Compare pointer"); drain_native_input();
    check(!compare->previewActive() && editor_.effects.effect_compare_token() == 0 && edit_unchanged(),
          "Compare pointer release restores normal evaluation");
    QToolTip::hideText(); settle_compositor_for_capture();
    check(externally_composed_canvas_region(*canvas_, artwork_region) == corrected_pixels,
          "Compare restores composed artwork pixels");
    key(VK_SPACE, true);
    check(compare->previewActive() && editor_.effects.effect_compare_token() != 0 && edit_unchanged(),
          "Compare keyboard hold is history-free");
    key(VK_SPACE, false);
    check(!compare->previewActive() && editor_.effects.effect_compare_token() == 0 && edit_unchanged(),
          "Compare keyboard release restores normal evaluation");
    tap(VK_ESCAPE);
    check(!expanded->isVisible() && graph() && graph()->window() == this && edit_unchanged(),
          "idle Escape docks editor without history");
    capture("native-docked.png");
    QFile fixture(output + "/rgb-curves.vecto");
    const auto encoded = QByteArray::fromStdString(DocumentCodec::encode(editor_.session.document()));
    check(fixture.open(QIODevice::WriteOnly) && fixture.write(encoded) == encoded.size(), "write authored fixture");
    QFile runtime(output + "/runtime.txt");
    const auto metadata = QStringLiteral("Qt=%1\nshell=%2x%3 logical\nDPR=%4\nscreen=%5\nlocale=%6\nexecutable=%7\n")
        .arg(QString::fromLatin1(qVersion())).arg(width()).arg(height()).arg(devicePixelRatioF(), 0, 'f', 3)
        .arg(screen()->name(), locale().name(), QApplication::applicationFilePath()).toUtf8();
    check(runtime.open(QIODevice::WriteOnly) && runtime.write(metadata) == metadata.size(), "write runtime identity");
    std::fprintf(stdout, "FX-010 bounded native smoke: shell=%dx%d DPR=%.3f; no DPI matrix or performance qualification\n",
                 width(), height(), devicePixelRatioF());
    finish();
  }
