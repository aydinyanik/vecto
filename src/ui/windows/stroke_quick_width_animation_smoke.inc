// A8: production quick-width input, shared Reset boundary and duplicate popover exposure.
{
  if (!check(editor_.session.new_document().ok && editor_.timeline.set_auto_key(false).ok &&
      editor_.timeline.set_default_interpolation(AnimationInterpolation::linear).ok && editor_.creation.create_rectangle().ok,
      "Quick Stroke width fixture")) return false;
  const auto first_owner = *editor_.session.selection().primary;
  if (!check(editor_.creation.create_star().ok, "Quick Stroke heterogeneous owner")) return false;
  const auto second_owner = *editor_.session.selection().primary;
  std::vector<AppearanceEntrySelection> entries;
  for (const auto& owner : {first_owner, second_owner}) {
    const AppearanceTarget target{AppearanceOwnerKind::base, owner};
    if (!check(editor_.appearance.add_appearance_entry(target, AppearanceEntryKind::stroke).ok, "Quick Stroke entry")) return false;
    entries.push_back({target, editor_.session.document().appearance.appearance_entries(target)->back().id});
  }
  check(editor_.appearance.set_appearance_properties({entries[0]}, {.stroke_width=7.}).ok &&
      editor_.appearance.set_appearance_properties({entries[1]}, {.stroke_width=15.}).ok &&
      editor_.session.set_selection({first_owner, second_owner}, first_owner).ok, "Quick Stroke mixed widths");
  canvas_->activate_move_tool(false); sync_panels(); wait(30);
  auto* field = findChild<QDoubleSpinBox*>(QStringLiteral("ActiveStrokeWidth"));
  if (!check(field && field->isVisible() && field->property("animatable").toBool() &&
      field->property("vectoMixed").toBool(), "Quick Stroke production mixed field")) return false;
  auto* line = field->findChild<QLineEdit*>();
  const auto width_address = [&](std::size_t i) {
    return AnimationPropertyAddress{entries[i].target.id, stroke_animation_property(entries[i].entry, "stroke_width")};
  };
  const auto enabled_address = [&](std::size_t i) {
    return AnimationPropertyAddress{entries[i].target.id, appearance_compositing_property(entries[i].entry, "enabled")};
  };
  const auto width = [&](const Document& document, std::size_t i) {
    const auto address = width_address(i);
    return std::get<double>(*animation_base_value(document, address.owner, address.property));
  };
  const auto track = [&](const AnimationPropertyAddress& address) {
    return editor_.session.document().find_base_animation_track(address.owner, address.property);
  };
  const auto input = [&](QDoubleSpinBox* target, double value, bool finish = true, bool cancel = false) {
    auto* edit = target->findChild<QLineEdit*>(); edit->setFocus(); QApplication::processEvents();
    check(edit->hasFocus(), "Stroke numeric input owns focus"); edit->selectAll();
    QKeyEvent text(QEvent::KeyPress, 0, Qt::NoModifier, QString::number(value));
    QApplication::sendEvent(edit, &text);
    if (finish) {
      key(edit, cancel ? Qt::Key_Escape : Qt::Key_Return); edit->clearFocus(); QApplication::processEvents();
      sync_panels(); check(!editor_.session.transaction_active(), "Stroke numeric input completes its transaction");
    }
  };
  const auto click_control = [&](QWidget* target, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    const auto local = modifiers.testFlag(Qt::AltModifier) ? QPointF(8, target->height() / 3) : QPointF(target->rect().center());
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
      QMouseEvent event(type, local, target->mapToGlobal(local.toPoint()), Qt::LeftButton,
          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, modifiers);
      QApplication::sendEvent(target, &event);
    }
    QApplication::processEvents();
  };
  const auto reset = [&](QWidget* target) {
    bool invoked{}; QTimer poll; poll.setInterval(5); QElapsedTimer elapsed; elapsed.start();
    connect(&poll, &QTimer::timeout, this, [&] {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (!menu || !menu->isVisible()) {
        if (elapsed.elapsed() > 2000) poll.stop();
        return;
      }
      poll.stop();
      for (auto* action : menu->actions()) if (action->text() == QStringLiteral("Reset to Default")) {
        check(action->isEnabled(), "Stroke numeric Reset is eligible");
        menu->setActiveAction(action); key(menu, Qt::Key_Return); invoked = true; break;
      }
      menu->close();
    });
    poll.start();
    QContextMenuEvent event(QContextMenuEvent::Keyboard, target->rect().center(), target->mapToGlobal(target->rect().center()));
    QApplication::sendEvent(target, &event); wait(20); target->clearFocus(); QApplication::processEvents(); sync_panels();
    check(invoked && !editor_.session.transaction_active(), "Stroke Reset runs after pending numeric completion");
  };
  auto before = editor_.session.document(); auto history = editor_.session.undo_size();
  input(field, 12.);
  check(width(editor_.session.document(), 0) == 12. && width(editor_.session.document(), 1) == 12. &&
      editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == before,
      "Quick width base multi-edit has one exact undo"); sync_panels();
  check(editor_.appearance.set_appearance_properties({entries[1]}, {.enabled=false}).ok, "Quick width explicit zero fixture");
  const auto disabled_zero = editor_.session.document(); sync_panels(); input(field, 0.);
  check(width(editor_.session.document(), 0) == 0. && width(editor_.session.document(), 1) == 0. &&
      std::get<bool>(*animation_base_value(editor_.session.displayed_document(), enabled_address(1).owner, enabled_address(1).property)) &&
      editor_.session.undo().ok && editor_.session.document() == disabled_zero && editor_.session.undo().ok && editor_.session.document() == before,
      "Quick width enabling preserves an explicitly entered zero and exact history"); sync_panels();
  click_control(line, Qt::AltModifier); sync_panels();
  if (!check(track(width_address(0)) && track(width_address(1)), "Quick width Alt-click keys both owners")) return false;
  check(editor_.timeline.component_animation_command({enabled_address(0), enabled_address(1)}, ComponentKeyCommand::set).ok,
      "Quick width independently keyed enabled companions");
  const auto enabled_first = *track(enabled_address(0)), enabled_second = *track(enabled_address(1));
  const auto bases = editor_.session.document();
  check(editor_.timeline.set_current_frame(10).ok, "Quick width active frame"); sync_panels();
  before = editor_.session.document(); history = editor_.session.undo_size(); input(field, 28.);
  if (!check(width(editor_.session.document(), 0) == 7. && width(editor_.session.document(), 1) == 15. &&
      width(editor_.session.displayed_document(), 0) == 28. && width(editor_.session.displayed_document(), 1) == 28. &&
      *track(enabled_address(0)) == enabled_first && *track(enabled_address(1)) == enabled_second,
      "Quick width keys only width without rekeying an already-enabled companion")) return false;
  const auto active = editor_.session.document();
  check(editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == before &&
      editor_.session.redo().ok && editor_.session.document() == active, "Quick width active edit has exact history"); sync_panels();
  history = editor_.session.undo_size(); const auto widgets = context_->findChildren<QWidget*>();
  for (int sample = 0; sample < 24; ++sample) {
    const int frame = sample % 3 == 0 ? 0 : sample % 3 == 1 ? 5 : 10;
    check(editor_.timeline.set_current_frame(frame).ok, "Quick width sample frame"); sync_panels();
    check(findChild<QDoubleSpinBox*>(QStringLiteral("ActiveStrokeWidth")) == field &&
        context_->findChildren<QWidget*>() == widgets && field->property("vectoMixed").toBool() == (frame != 10) &&
        (frame != 10 || field->value() == 28.) && editor_.session.document() == active && editor_.session.undo_size() == history,
        "Quick width sampled mixed display retains widgets, intent and history");
  }
  check(editor_.timeline.set_current_frame(5).ok, "Quick width pending Reset frame"); sync_panels();
  input(field, 40., true, true);
  check(editor_.session.document() == active && editor_.session.undo_size() == history, "Quick width Escape cancels keyed preview");
  input(field, 33., false); const auto pending = editor_.session.document();
  check(editor_.session.transaction_active(), "Quick width has pending numeric input"); reset(field);
  const auto reset_document = editor_.session.document();
  check(width(editor_.session.displayed_document(), 0) == 3. && width(editor_.session.displayed_document(), 1) == 3. &&
      width(reset_document, 0) == width(bases, 0) && width(reset_document, 1) == width(bases, 1) &&
      editor_.session.undo_size() == history + 2 && editor_.session.undo().ok && editor_.session.document() == pending &&
      editor_.session.undo().ok && editor_.session.document() == active && editor_.session.redo().ok && editor_.session.redo().ok &&
      editor_.session.document() == reset_document, "Quick width pending edit and keyed default keep separate exact history");
  const auto first_track = track(width_address(0))->id, second_track = track(width_address(1))->id;
  check(editor_.timeline.set_animation_track_enabled(first_track, false).ok && editor_.timeline.delete_animation_track(second_track).ok &&
      editor_.timeline.set_auto_key(true).ok && editor_.timeline.set_current_frame(20).ok, "Quick width disabled/Auto Key fixture"); sync_panels();
  before = editor_.session.document(); history = editor_.session.undo_size(); input(field, 16.);
  const auto automatic = editor_.session.document();
  check(width(automatic, 0) == 16. && width(automatic, 1) == 15. && width(editor_.session.displayed_document(), 1) == 16. &&
      *track(width_address(0)) == *before.find_base_animation_track(first_track) && track(width_address(1))->keys.size() == 1 &&
      *track(enabled_address(0)) == enabled_first && *track(enabled_address(1)) == enabled_second &&
      editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == before &&
      editor_.session.redo().ok && editor_.session.document() == automatic,
      "Quick width mixed disabled/Auto Key edit preserves companions and exact history");
  check(editor_.appearance.set_appearance_properties({entries[1]}, {.enabled=false}).ok, "Quick width disabled Stroke fixture");
  sync_panels(); input(field, 18.);
  check(std::get<bool>(*animation_base_value(editor_.session.displayed_document(), enabled_address(1).owner,
      enabled_address(1).property)) && *track(enabled_address(0)) == enabled_first,
      "Quick width still enables a disabled Stroke without rekeying the already-enabled owner");

  // The Appearance quick popover hosts the same Stroke controls, with its own focus boundary.
  check(editor_.session.set_selection(first_owner).ok && editor_.timeline.set_auto_key(false).ok &&
      editor_.timeline.set_animation_track_enabled(first_track, true).ok, "Stroke popover keyed fixture"); sync_panels();
  auto* settings = findChild<QAbstractButton*>(QStringLiteral("StrokeAppearanceSettings"));
  if (!check(settings, "Stroke quick settings button")) return false;
  click_control(settings); wait(20);
  auto* popover = findChild<QFrame*>(QStringLiteral("AppearanceSettingsPopover"));
  auto* popover_width = popover ? popover->findChild<QDoubleSpinBox*>(QStringLiteral("StrokeWidthField")) : nullptr;
  if (!check(popover && popover->isVisible() && popover_width && popover_width->isVisible() &&
      popover_width->property("animatable").toBool(), "Stroke popover exposes the production width binding")) return false;
  before = editor_.session.document(); history = editor_.session.undo_size(); input(popover_width, 24.);
  const auto popover_edit = editor_.session.document();
  check(width(editor_.session.displayed_document(), 0) == 24. && width(popover_edit, 0) == width(before, 0) &&
      editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == before &&
      editor_.session.redo().ok && editor_.session.document() == popover_edit, "Stroke popover keys through the same exact-history route");
  reset(popover_width);
  check(width(editor_.session.displayed_document(), 0) == 3. && width(editor_.session.document(), 0) == width(before, 0),
      "Stroke popover Reset preserves keyed base intent");
  popover->hide(); sync_panels();
  Document decoded;
  check(DocumentCodec::decode(DocumentCodec::encode(editor_.session.document()), decoded).ok && decoded == editor_.session.document(),
      "Quick/popover Stroke width tracks, disabled states and bases persist exactly");
}
