  bool exercise_extrude_appearance_contract() {
    const auto created = editor_.creation.create_generate(
        vecto::core::GenerateModifierKind::extrude,
        vecto::core::CreationMode::normal);
    if (!created.ok || !editor_.session.selection().primary) {
      std::fprintf(stderr, "extrude contract: create_generate failed: %s\n", created.message.c_str());
      return false;
    }
    sync_panels();

    QStringList labels;
    for (int index = 0; index < attributes_panel_->tabs()->count(); ++index)
      labels.push_back(attributes_panel_->tabs()->tabText(index));
    auto* show_sides = attributes_panel_->generate_attributes()->findChild<QCheckBox*>(
        QStringLiteral("Generate_extrude.show_sides"));
    auto* show_rear = attributes_panel_->generate_attributes()->findChild<QCheckBox*>(
        QStringLiteral("Generate_extrude.show_rear"));
    const auto* appearance = editor_.session.document().appearance.appearance_of(
        *editor_.session.selection().primary);
    bool passed = show_sides && show_rear && show_sides->isChecked() &&
        show_rear->isChecked() && appearance &&
        attributes_panel_->tabs()->indexOf(attributes_panel_->appearance_attributes()) >= 0;
    if (!passed) {
      std::fprintf(stderr,
                   "extrude contract: sides=%d rear=%d sides_checked=%d rear_checked=%d "
                   "appearance=%d tabs=[%s]\n",
                   show_sides != nullptr, show_rear != nullptr,
                   show_sides && show_sides->isChecked(), show_rear && show_rear->isChecked(),
                   appearance != nullptr, qPrintable(labels.join(QStringLiteral(" | "))));
    }

    if (attributes_panel_->tabs()->indexOf(attributes_panel_->appearance_attributes()) < 0) {
      std::fprintf(stderr, "extrude contract: no Appearance page in the tabs\n");
      return false;
    }
    attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->appearance_attributes());
    QApplication::processEvents();
    attributes_panel_->appearance_attributes()->refresh();
    auto* rows = attributes_panel_->appearance_attributes()->findChild<QListWidget*>(
        QStringLiteral("AppearanceUnifiedRows"));
    if (!rows || rows->count() != 2) {
      std::fprintf(stderr, "extrude contract: appearance rows=%d (expected 2)\n",
                   rows ? rows->count() : -1);
      passed = false;
    }

    const auto source = editor_.creation.create_rectangle();
    const auto wrapped = source.ok ? editor_.creation.create_generate(
        vecto::core::GenerateModifierKind::extrude,
        vecto::core::CreationMode::parent) : source;
    const auto extrude_id = editor_.session.selection().primary;
    editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::parameter_widgets);
    sync_panels();
    canvas_->submit_scene();
    canvas_->update_overlays();
    QApplication::processEvents();
    const auto geometry = canvas_->extrude_vector_handle_geometry();
    const auto* before = extrude_id
        ? editor_.session.document().find_generate_modifier(*extrude_id) : nullptr;
    const double before_distance = before ? before->distance : 0.0;
    const double before_direction = before ? before->direction : 0.0;
    const auto undo_before = editor_.session.undo_size();
    if (geometry && before) {
      const QPointF start = geometry->center();
      const QPointF target = start + QPointF{31.0, -19.0};
      QMouseEvent press(QEvent::MouseButtonPress, start,
                        canvas_->mapToGlobal(start.toPoint()), Qt::LeftButton,
                        Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &press);
      QMouseEvent move(QEvent::MouseMove, target,
                       canvas_->mapToGlobal(target.toPoint()), Qt::NoButton,
                       Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &move);
      QMouseEvent release(QEvent::MouseButtonRelease, target,
                          canvas_->mapToGlobal(target.toPoint()), Qt::LeftButton,
                          Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &release);
    }
    const auto* after = extrude_id
        ? editor_.session.document().find_generate_modifier(*extrude_id) : nullptr;
    const bool handle_ok = source.ok && wrapped.ok && geometry.has_value() && after &&
        !editor_.session.transaction_active() && editor_.session.undo_size() == undo_before + 1 &&
        std::abs(after->distance - before_distance) > 0.1 &&
        std::abs(after->direction - before_direction) > 0.1;
    if (!handle_ok) {
      std::fprintf(stderr,
                   "extrude contract: handle source=%d wrapped=%d (%s) geometry=%d after=%d "
                   "transaction=%d undo=%zu->%zu distance=%.3f->%.3f direction=%.3f->%.3f\n",
                   source.ok, wrapped.ok, wrapped.message.c_str(), geometry.has_value(),
                   after != nullptr, editor_.session.transaction_active(), undo_before,
                   editor_.session.undo_size(), before_distance, after ? after->distance : 0.0,
                   before_direction, after ? after->direction : 0.0);
    }
    passed &= handle_ok;
    if (after) {
      passed &= editor_.session.undo().ok;
      const auto* undone = editor_.session.document().find_generate_modifier(*extrude_id);
      passed &= undone && std::abs(undone->distance - before_distance) < 1.0e-6 &&
          std::abs(undone->direction - before_direction) < 1.0e-6;
      passed &= editor_.session.redo().ok;
    }
    const bool maze = exercise_maze_endpoint_contract();
    if (!maze) std::fprintf(stderr, "extrude contract: maze endpoint contract failed\n");
    return maze && passed;
  }
