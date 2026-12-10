void VectoWindow::dispatch(vecto::core::CommandId command) {
  vecto::core::ActionResult result{false, "unsupported command"};
  switch (command) {
    case vecto::core::CommandId::create_rectangle: result = editor_.creation.create_rectangle(); break;
    case vecto::core::CommandId::create_point_cloud: result = editor_.creation.create_point_cloud(); break;
    case vecto::core::CommandId::create_bend: result = editor_.creation.create_bend(); break;
    case vecto::core::CommandId::create_wave: result = editor_.creation.create_wave(); break;
    case vecto::core::CommandId::create_twist: result = editor_.creation.create_twist(); break;
    case vecto::core::CommandId::create_taper: result = editor_.creation.create_taper(); break;
    case vecto::core::CommandId::create_boolean: result = editor_.creation.create_boolean(); break;
    case vecto::core::CommandId::create_blend: result = editor_.creation.create_blend(); break;
    case vecto::core::CommandId::create_cloner: result = editor_.creation.create_cloner(); break;
    case vecto::core::CommandId::create_circle: result = editor_.creation.create_circle(); break;
    case vecto::core::CommandId::create_arc: result = editor_.creation.create_arc(); break;
    case vecto::core::CommandId::create_pie: result = editor_.creation.create_pie(); break;
    case vecto::core::CommandId::create_star: result = editor_.creation.create_star(); break;
    case vecto::core::CommandId::create_polygon: result = editor_.creation.create_polygon(); break;
    case vecto::core::CommandId::create_donut: result = editor_.creation.create_donut(); break;
    case vecto::core::CommandId::create_line: result = editor_.creation.create_line(); break;
    case vecto::core::CommandId::create_arrow: result = editor_.creation.create_arrow(); break;
    case vecto::core::CommandId::create_capsule: result = editor_.creation.create_capsule(); break;
    case vecto::core::CommandId::create_cross: result = editor_.creation.create_cross(); break;
    case vecto::core::CommandId::create_spiral: result = editor_.creation.create_spiral(); break;
    case vecto::core::CommandId::create_gear: result = editor_.creation.create_gear(); break;
    case vecto::core::CommandId::create_trapezoid: result = editor_.creation.create_trapezoid(); break;
    case vecto::core::CommandId::create_parallelogram:
      result = editor_.creation.create_parallelogram(); break;
    case vecto::core::CommandId::create_speech_bubble:
      result = editor_.creation.create_speech_bubble(); break;
    case vecto::core::CommandId::create_heart: result = editor_.creation.create_heart(); break;
    case vecto::core::CommandId::create_cloud: result = editor_.creation.create_cloud(); break;
    case vecto::core::CommandId::create_crescent: result = editor_.creation.create_crescent(); break;
    case vecto::core::CommandId::create_teardrop: result = editor_.creation.create_teardrop(); break;
    case vecto::core::CommandId::create_grid: result = editor_.creation.create_grid(); break;
    case vecto::core::CommandId::create_tetromino: result = editor_.creation.create_tetromino(); break;
    case vecto::core::CommandId::create_rose: result = editor_.creation.create_rose(); break;
    case vecto::core::CommandId::create_maurer_rose: result = editor_.creation.create_maurer_rose(); break;
    case vecto::core::CommandId::create_lissajous: result = editor_.creation.create_lissajous(); break;
    case vecto::core::CommandId::create_hypocycloid: result = editor_.creation.create_hypocycloid(); break;
    case vecto::core::CommandId::create_fractal_curve: result = editor_.creation.create_fractal_curve(); break;
    case vecto::core::CommandId::create_qr_code: result = editor_.creation.create_node(vecto::core::NodeKind::qr_code, vecto::core::CreationMode::normal); break;
    case vecto::core::CommandId::create_barcode:
      result = editor_.creation.create_node(vecto::core::NodeKind::barcode, vecto::core::CreationMode::normal);
      break;
    case vecto::core::CommandId::create_pattern_grid: result = editor_.creation.create_node(vecto::core::NodeKind::pattern_grid, vecto::core::CreationMode::normal); break;
    case vecto::core::CommandId::activate_pencil:
      canvas_->activate_pencil_tool(); result = {true, {}}; break;
    case vecto::core::CommandId::new_document: result = editor_.session.new_document(); break;
    case vecto::core::CommandId::undo: navigate_history(false); return;
    case vecto::core::CommandId::redo: navigate_history(true); return;
    default: break;
  }
  if (result.ok) {
    canvas_->submit_scene();
    sync_panels();
  } else {
    show_status(QString::fromStdString(result.message));
  }
}

bool VectoWindow::typing_context() const {
  // A Node Graph card field types its digits and letters; they never run tool shortcuts.
  auto* focus = vecto::ui::windows::keyboard_focus_widget(QApplication::focusWidget());
  if (focus && focus->property("historyImePreedit").toBool()) return true;
  // Custom-painted cell editors (the Xsheet) take unmodified keys only; chords stay commands.
  if (focus && focus->property("vectoTextEntry").toBool())
    return !(QApplication::keyboardModifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
  // Scrub fields keep focus while their line editor is read-only. Only actual
  // text entry should suppress application shortcuts, not an idle numeric field.
  if (auto* spin = history_spin_box(focus))
    focus = spin->findChild<QLineEdit*>(QString{}, Qt::FindDirectChildrenOnly);
  if (focus && focus->property("historyImePreedit").toBool()) return true;
  if (auto* line = qobject_cast<QLineEdit*>(focus)) return !line->isReadOnly();
  if (auto* text = qobject_cast<QPlainTextEdit*>(focus)) return !text->isReadOnly();
  if (auto* text = qobject_cast<QTextEdit*>(focus)) return !text->isReadOnly();
  return false;
}
