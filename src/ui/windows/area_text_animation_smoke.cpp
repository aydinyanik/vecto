#include "desktop_harness_window.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_node_handles.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/image_intent.hpp"

#include <utility>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto_desktop {

bool DesktopHarnessWindow::run_area_text_animation_smoke() {
  using namespace vecto::core;
  smoke_ = true;
  bool passed = true;
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "Area Text animation: %s\n", label); }
    return ok;
  };
  const auto wait = [](int ms) {
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < ms) { QApplication::processEvents(); QThread::msleep(1); }
  };
  const auto mouse = [&](QEvent::Type type, QPointF point, Qt::MouseButton button) {
    QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
        type == QEvent::MouseMove ? Qt::NoButton : button,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : button, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &event);
  };
  if (!check(editor_.session.new_document().ok && editor_.creation.create_area_text({180, 180}, {540, 420}).ok &&
      editor_.text.replace_text_selection("Area frame animation").ok && editor_.text.commit_text_edit().ok, "fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto base = *editor_.session.document().find_text(owner);
  const auto initial = editor_.session.document(); const auto initial_history = editor_.session.undo_size();
  editor_.timeline.set_default_interpolation(AnimationInterpolation::linear);
  canvas_->activate_move_tool(); editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box);
  editor_.tools.set_canvas_resize_mode(CanvasResizeMode::shape);
  resize(1920, 1080); raise(); activateWindow(); sync_panels(); canvas_->fit_canvas(); wait(150);
  const auto position = [&] { return canvas_->selection_overlay().selection_quad()[2]; };
  const auto menu_command = [&](bool reset, QString expected_state) {
    bool activated = false;
    QTimer poll; poll.setInterval(5); QElapsedTimer elapsed; elapsed.start();
    connect(&poll, &QTimer::timeout, this, [&] {
      auto* menu = findChild<QMenu*>(QStringLiteral("areaTextFrameMenu"));
      if (elapsed.elapsed() > 2000) { poll.stop(); if (menu) menu->close(); return; }
      if (!menu || !menu->isVisible()) return;
      auto* status = menu->findChild<QLabel*>(QStringLiteral("areaTextFrameAnimationState"));
      check(status && status->property("animationState").toString() == expected_state,
          "frame context uses sampled authored-field animation feedback");
      auto* target = reset ? menu : menu->findChild<QMenu*>(QStringLiteral("pathPointAnimationMenu"));
      auto* action = menu->findChild<QAction*>(reset ? QStringLiteral("areaTextFrameReset") : QStringLiteral("pathPointSetKey"));
      if (!check(target && action && action->isEnabled(), "frame key/restore action is eligible")) {
        poll.stop(); menu->close(); return;
      }
      poll.stop(); activated = true;
      if (target != menu) {
        menu->setActiveAction(target->menuAction());
        QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier); QApplication::sendEvent(menu, &right);
      }
      target->setActiveAction(action);
      QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier); QApplication::sendEvent(target, &enter);
    });
    poll.start(); const auto at = position();
    mouse(QEvent::MouseButtonPress, at, Qt::RightButton); mouse(QEvent::MouseButtonRelease, at, Qt::RightButton);
    while (poll.isActive()) { QApplication::processEvents(); QThread::msleep(1); }
    QApplication::processEvents(); canvas_->clearFocus(); QApplication::processEvents();
    return check(activated, "native frame context command activates");
  };
  if (!menu_command(false, "not animated")) return false;
  for (const auto property : {kTextFrameWidth, kTextFrameHeight})
    if (!check(editor_.session.document().find_base_animation_track(owner, property), "frame context manually keys dimensions")) return false;
  check(editor_.timeline.set_current_frame(10).ok, "resize frame"); sync_panels();
  const auto drag = [&](bool cancel) {
    const auto from = position(), to = from + QPointF(50, 35);
    mouse(QEvent::MouseButtonPress, from, Qt::LeftButton); mouse(QEvent::MouseMove, to, Qt::LeftButton); wait(40);
    check(editor_.session.transaction_active(), "native frame handle previews an edit");
    if (cancel) {
      QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier); QApplication::sendEvent(canvas_, &escape);
    }
    mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton); wait(40);
    check(!editor_.session.transaction_active(), "native frame handle finishes its transaction");
  };
  const auto keyed = editor_.session.document(); const auto history = editor_.session.undo_size();
  drag(true); check(editor_.session.document() == keyed && editor_.session.undo_size() == history, "Escape restores frame and keys");
  drag(false);
  const auto resized = editor_.session.document();
  check(*resized.find_text(owner) == base && editor_.session.undo_size() == history + 1,
      "ordinary active-track frame resize preserves authored text and has one undo");
  for (const auto property : {kTextFrameWidth, kTextFrameHeight})
    check(resized.find_base_animation_track(owner, property)->keys.size() == 2, "ordinary frame resize keys both dimensions");
  check(editor_.session.undo().ok && editor_.session.document() == keyed && editor_.session.redo().ok && editor_.session.document() == resized,
      "native frame resize has exact undo/redo");
  for (const double frame : {0.0, 5.0, 10.0}) {
    check(editor_.timeline.set_current_frame(frame).ok, "sample frame"); sync_panels();
    const auto fresh = sampled_document_at_frame(resized, frame, 100, {owner});
    const auto* text = fresh->find_text(owner);
    const auto expected = canvas_->view_point_for_world(transform_point(*fresh->world_matrix(owner),
        {text->frame_width, text->frame_height}));
    check(QLineF(position(), expected).length() < 0.01 && editor_.session.document() == resized,
        "production frame handles follow the sampled dimensions without baking source");
  }
  if (!menu_command(true, "key on current frame")) return false;
  check(editor_.session.displayed_document().find_text(owner)->frame_width == base.frame_width &&
      editor_.session.displayed_document().find_text(owner)->frame_height == base.frame_height &&
      *editor_.session.document().find_text(owner) == base, "restore authors current keys at base dimensions");
  const auto restored = editor_.session.document();
  check(editor_.session.undo().ok && editor_.session.document() == resized && editor_.session.redo().ok && editor_.session.document() == restored &&
      editor_.session.undo().ok, "restore authored frame has independent exact undo/redo");
  const auto width = *editor_.session.document().find_base_animation_track(owner, kTextFrameWidth);
  check(editor_.timeline.set_animation_track_enabled(width.id, false).ok && editor_.timeline.set_auto_key(true).ok, "disabled width with Auto Key");
  sync_panels(); drag(false);
  check(editor_.session.document().find_text(owner)->frame_width != base.frame_width &&
      editor_.session.document().find_text(owner)->frame_height == base.frame_height &&
      editor_.session.document().find_base_animation_track(width.id)->keys == width.keys,
      "disabled frame dimension edits base while the enabled companion keys");
  while (editor_.session.undo_size() > initial_history)
    if (!check(editor_.session.undo().ok, "restore frame fixture history")) return false;
  check(editor_.session.document() == initial, "restore original authored frame"); sync_panels();
  drag(false);
  check(editor_.session.document().find_base_animation_track(owner, kTextFrameWidth) &&
      editor_.session.document().find_base_animation_track(owner, kTextFrameHeight) && *editor_.session.document().find_text(owner) == base,
      "native Shape resize Auto Keys previously untracked frame dimensions without baking");
  return passed;
}

bool DesktopHarnessWindow::run_artistic_text_animation_smoke() {
  using namespace vecto::core;
  smoke_ = true; bool passed = true;
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "Artistic Text animation: %s\n", label); }
    return ok;
  };
  const auto wait = [](int ms) { QElapsedTimer clock; clock.start();
    while (clock.elapsed() < ms) { QApplication::processEvents(); QThread::msleep(1); } };
  const auto key = [](QWidget* field, int code, QString text = {}) {
    for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
      QKeyEvent event(type, code, Qt::NoModifier, text); QApplication::sendEvent(field, &event);
    }
    QApplication::processEvents();
  };
  const auto mouse = [](QWidget* field, QEvent::Type type, QPointF point,
                         Qt::MouseButton button, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QMouseEvent event(type, point, field->mapToGlobal(point.toPoint()),
        type == QEvent::MouseMove ? Qt::NoButton : button,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : button, modifiers);
    QApplication::sendEvent(field, &event);
  };
  const auto alt = [&](QWidget* field) {
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease})
      mouse(field, type, {8, field->height() / 2.0}, Qt::LeftButton, Qt::AltModifier);
    QApplication::processEvents();
  };
  if (!check(editor_.session.new_document().ok && editor_.paths.activate_pen().ok && editor_.paths.begin_pen_path({100, 300}).ok &&
      editor_.paths.append_pen_anchor({700, 300}).ok && editor_.paths.finish_pen_path().ok && editor_.paths.deactivate_pen().ok,
      "curve fixture")) return false;
  const auto curve = *editor_.session.selection().primary;
  // Keep the fixture within its range so automatic text-fit extension is not
  // an additional authored edit when the live text session opens.
  if (!check(editor_.creation.create_artistic_text(curve, 0, .1).ok && editor_.text.replace_text_selection("Anim").ok &&
      editor_.text.commit_text_edit().ok && editor_.timeline.set_default_interpolation(AnimationInterpolation::linear).ok,
      "text fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto base = *editor_.session.document().find_text(owner); const auto original = editor_.session.document();
  const auto original_history = editor_.session.undo_size();
  canvas_->activate_artistic_text_tool(); resize(1920, 1080); raise(); activateWindow();
  sync_panels(); canvas_->fit_canvas(); wait(150);
  const std::array properties{kTextPathNormalOffset, kTextPathFlipDirection, kTextPathDeform};
  const std::array<QWidget*, 3> fields{artistic_text_context_->offset(), artistic_text_context_->flip(), artistic_text_context_->deform()};
  auto* line = artistic_text_context_->offset()->findChild<QLineEdit*>();
  const std::array<QWidget*, 3> surfaces{line, artistic_text_context_->flip(), artistic_text_context_->deform()};
  const auto edit = [&](std::size_t i) {
    surfaces[i]->setFocus();
    if (i == 0) { line->selectAll(); key(line, 0, QString::number(artistic_text_context_->offset()->value() + 20));
      key(line, Qt::Key_Return); }
    else key(surfaces[i], Qt::Key_Space);
    surfaces[i]->clearFocus(); QApplication::processEvents(); sync_panels();
  };
  const auto reset = [&](QWidget* surface) {
    bool activated = false; QTimer poll; poll.setInterval(5); QElapsedTimer clock; clock.start();
    connect(&poll, &QTimer::timeout, this, [&] {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (clock.elapsed() > 2000) { poll.stop(); if (menu) menu->close(); return; }
      if (!menu) return;
      for (auto* action : menu->actions()) if (action->text() == "Reset to Default") {
        poll.stop(); activated = true; menu->setActiveAction(action); key(menu, Qt::Key_Return); return;
      }
    });
    poll.start(); QContextMenuEvent event(QContextMenuEvent::Keyboard, surface->rect().center(),
        surface->mapToGlobal(surface->rect().center())); QApplication::sendEvent(surface, &event);
    while (poll.isActive()) wait(1);
    QApplication::processEvents(); surface->clearFocus(); QApplication::processEvents();
    return check(activated, "production default menu");
  };
  for (std::size_t i = 0; i < fields.size(); ++i) {
    if (!check(fields[i]->isVisible() && fields[i]->property("animatable").toBool(), "visible bound quick field")) return false;
    alt(surfaces[i]);
    if (!check(editor_.session.document().find_base_animation_track(owner, properties[i]) &&
        fields[i]->property("animationState").toString() == "key on current frame", "quick field manual key feedback")) return false;
  }
  check(editor_.timeline.set_current_frame(10).ok, "tracked frame"); sync_panels();
  for (std::size_t i = 0; i < fields.size(); ++i) edit(i);
  const auto keyed = editor_.session.document(); const auto widgets = findChildren<QWidget*>().size();
  for (const auto property : properties) check(keyed.find_base_animation_track(owner, property)->keys.size() == 2,
      "ordinary control edits keyed channel");
  check(*keyed.find_text(owner) == base && !editor_.session.transaction_active(), "tracked controls preserve authored intent");
  Document decoded;
  check(DocumentCodec::decode(DocumentCodec::encode(keyed), decoded).ok && decoded == keyed, "typed key persistence");
  for (const int frame : {0, 5, 10, 0, 10}) {
    check(editor_.timeline.set_current_frame(frame).ok, "scrub frame"); sync_panels();
    const auto sampled = sampled_document_at_frame(keyed, frame, 100, {owner});
    const auto& path = *sampled->find_text(owner)->path_binding;
    check(std::abs(artistic_text_context_->offset()->value() - path.normal_offset) < 1e-6 &&
        artistic_text_context_->flip()->isChecked() == path.flip_direction && artistic_text_context_->deform()->isChecked() == path.deform &&
        findChildren<QWidget*>().size() == widgets && editor_.session.document() == keyed,
        "retained quick controls display sampled scalar and Step values without baking");
  }
  for (std::size_t i = 0; i < fields.size(); ++i) {
    reset(surfaces[i]); const auto defaults = editor_.session.document();
    check(defaults != keyed && *defaults.find_text(owner) == base && editor_.session.undo().ok && editor_.session.document() == keyed &&
        editor_.session.redo().ok && editor_.session.document() == defaults && editor_.session.undo().ok, "keyed default exact history");
    const auto id = keyed.find_base_animation_track(owner, properties[i])->id;
    check(editor_.timeline.set_animation_track_enabled(id, false).ok && editor_.timeline.set_auto_key(true).ok, "disabled track setup");
    sync_panels(); edit(i);
    check(editor_.session.document().find_base_animation_track(id)->keys == keyed.find_base_animation_track(id)->keys &&
        animation_base_value(editor_.session.document(), owner, properties[i]) != animation_base_value(keyed, owner, properties[i]),
        "disabled controls edit base with Auto Key and preserve keys");
    check(editor_.session.undo().ok && editor_.session.undo().ok && editor_.timeline.set_auto_key(false).ok && editor_.session.document() == keyed,
        "disabled edit undo restoration"); sync_panels();
  }
  line->setFocus(); line->selectAll(); key(line, 0, "99"); key(line, Qt::Key_Escape);
  check(editor_.session.document() == keyed && !editor_.session.transaction_active(), "quick numeric Escape restores intent");
  line->clearFocus();
  while (editor_.session.undo_size() > original_history) check(editor_.session.undo().ok, "restore initial quick fixture");
  check(editor_.session.document() == original && editor_.timeline.set_auto_key(true).ok, "Auto Key fixture"); sync_panels();
  for (std::size_t i = 0; i < fields.size(); ++i) edit(i);
  for (const auto property : properties) check(editor_.session.document().find_base_animation_track(owner, property), "Auto Key creates missing channel");
  check(*editor_.session.document().find_text(owner) == base && editor_.timeline.set_auto_key(false).ok, "Auto Key preserves authored base");
  while (editor_.session.undo_size() > original_history) check(editor_.session.undo().ok, "restore range fixture");
  check(editor_.timeline.set_current_frame(0).ok, "range initial frame"); sync_panels();
  const auto point = [&](double u) { return canvas_->view_point_for_world({100 + 600 * u, 300}); };
  const auto range_menu = [&](bool start, bool resetting = false) {
    const auto range = *editor_.session.displayed_document().find_text(owner)->path_binding;
    bool activated = false; QTimer poll; poll.setInterval(5); QElapsedTimer clock; clock.start();
    connect(&poll, &QTimer::timeout, this, [&] {
      auto* menu = findChild<QMenu*>(QStringLiteral("artisticTextRangeMenu"));
      if (clock.elapsed() > 2000) { poll.stop(); if (menu) menu->close(); return; }
      if (!menu || !menu->isVisible()) return;
      auto* target = resetting ? menu : menu->findChild<QMenu*>(QStringLiteral("pathPointAnimationMenu"));
      auto* action = menu->findChild<QAction*>(resetting ? QStringLiteral("artisticTextRangeReset") : QStringLiteral("pathPointSetKey"));
      if (!check(target && action && action->isEnabled(), "range key/default menu")) { poll.stop(); menu->close(); return; }
      poll.stop(); activated = true;
      if (target != menu) { menu->setActiveAction(target->menuAction()); key(menu, Qt::Key_Right); }
      target->setActiveAction(action); key(target, Qt::Key_Return);
    });
    poll.start(); const auto p = point(start ? range.start : range.end);
    mouse(canvas_, QEvent::MouseButtonPress, p, Qt::RightButton);
    mouse(canvas_, QEvent::MouseButtonRelease, p, Qt::RightButton);
    while (poll.isActive()) wait(1);
    wait(20); return check(activated, "native range context action");
  };
  range_menu(true); range_menu(false);
  if (!check(editor_.session.document().find_base_animation_track(owner, kTextPathStart) &&
      editor_.session.document().find_base_animation_track(owner, kTextPathEnd), "both bookends manually key")) return false;
  check(editor_.timeline.set_current_frame(10).ok && editor_.text.begin_text_edit(owner).ok, "live text range gesture"); sync_panels();
  const auto before_drag = editor_.session.document(); const auto drag_history = editor_.session.undo_size();
  const auto drag = [&](double to, bool cancel) {
    const auto range = *editor_.session.displayed_document().find_text(owner)->path_binding;
    mouse(canvas_, QEvent::MouseButtonPress, point(range.start), Qt::LeftButton);
    mouse(canvas_, QEvent::MouseMove, point(to), Qt::LeftButton); wait(40);
    if (cancel) key(canvas_, Qt::Key_Escape);
    else mouse(canvas_, QEvent::MouseButtonRelease, point(to), Qt::LeftButton);
    wait(20);
  };
  drag(.2, true);
  check(editor_.session.document() == before_drag && editor_.session.text_edit() && editor_.session.undo_size() == drag_history,
      "live text handle Escape restores keys and keeps text session");
  drag(.25, false);
  check(*editor_.session.document().find_text(owner) == base && editor_.session.document().find_base_animation_track(owner, kTextPathStart)->keys.size() == 2 &&
      editor_.session.undo_size() == drag_history && !editor_.session.transaction_active(), "live text handle stages key inside text session");
  check(editor_.text.commit_text_edit().ok && editor_.session.undo_size() == drag_history + 1, "live text session is one undo");
  const auto committed = editor_.session.document();
  const auto undone = editor_.session.undo();
  if (!check(undone.ok && editor_.session.document() == before_drag, "live text gesture exact undo")) {
    std::fprintf(stderr, "range undo: %s; text-equal=%d; tracks=%zu/%zu\n", undone.message.c_str(),
        *editor_.session.document().find_text(owner) == *before_drag.find_text(owner),
        editor_.session.document().base_animation_tracks().size(), before_drag.base_animation_tracks().size());
    for (const auto& track : editor_.session.document().base_animation_tracks()) {
      const auto* expected = before_drag.find_base_animation_track(track.id);
      if (!expected || track != *expected) std::fprintf(stderr, "changed undo track: %s\n", track.property.c_str());
    }
  }
  check(editor_.session.redo().ok && editor_.session.document() == committed, "live text gesture exact redo"); sync_panels();
  range_menu(true, true);
  check(*editor_.session.document().find_text(owner) == base && editor_.session.undo().ok && editor_.session.document() == committed,
      "range default edits keys and has independent undo");
  check(editor_.creation.create_artistic_text(curve, 0, .1).ok && editor_.text.replace_text_selection("Multi").ok &&
      editor_.text.commit_text_edit().ok && editor_.properties.set_properties({{std::string(kTextPathNormalOffset), 60.0},
      {std::string(kTextPathFlipDirection), true}, {std::string(kTextPathDeform), true}}).ok, "second text fixture");
  const auto second = *editor_.session.selection().primary;
  const auto second_base = *editor_.session.document().find_text(second);
  check(editor_.session.set_selection({owner, second, curve}, owner, false).ok, "heterogeneous quick-toolbar selection"); sync_panels();
  check(artistic_text_context_->offset()->property("vectoMixed").toBool() &&
      artistic_text_context_->flip()->checkState() == Qt::PartiallyChecked && artistic_text_context_->deform()->checkState() == Qt::PartiallyChecked,
      "mixed numeric and Boolean quick-toolbar feedback");
  for (std::size_t i = 0; i < fields.size(); ++i) {
    alt(surfaces[i]);
    check(editor_.session.document().find_base_animation_track(owner, properties[i]) &&
        editor_.session.document().find_base_animation_track(second, properties[i]) &&
        !editor_.session.document().find_base_animation_track(curve, properties[i]), "mixed manual key targets eligible text owners only");
    const auto before = editor_.session.document(); const auto history = editor_.session.undo_size();
    edit(i);
    check(*editor_.session.document().find_text(owner) == base && *editor_.session.document().find_text(second) == second_base &&
        animation_base_value(editor_.session.displayed_document(), owner, properties[i]) ==
          animation_base_value(editor_.session.displayed_document(), second, properties[i]) &&
        editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == before,
        "mixed ordinary edits preserve each base and have one exact undo"); sync_panels();
  }
  return passed;
}

bool DesktopHarnessWindow::run_canvas_bend_animation_smoke() {
  using namespace vecto::core;
  smoke_ = true;
  bool passed = true;
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "Canvas Bend animation: %s\n", label); }
    return ok;
  };
  const auto key = [](QWidget* field, int code, QString text = {}) {
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier, text);
    QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier, text);
    QApplication::sendEvent(field, &press); QApplication::sendEvent(field, &release);
    QApplication::processEvents();
  };
  const auto alt_click = [](QWidget* field) {
    const QPointF point(8, field->height() / 2.0);
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
      QMouseEvent event(type, point, field->mapToGlobal(point.toPoint()), Qt::LeftButton,
          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::AltModifier);
      QApplication::sendEvent(field, &event);
    }
    QApplication::processEvents();
  };
  const auto reset = [&](QWidget* field) {
    bool activated = false;
    QTimer poll; poll.setInterval(5); QElapsedTimer elapsed; elapsed.start();
    connect(&poll, &QTimer::timeout, this, [&] {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (elapsed.elapsed() > 2000) { poll.stop(); if (menu) menu->close(); return; }
      if (!menu) return;
      for (auto* action : menu->actions()) if (action->objectName() == "resetToDefault" ||
          action->text() == "Reset to Default") {
        poll.stop(); activated = true; menu->setActiveAction(action); key(menu, Qt::Key_Return); return;
      }
    });
    poll.start();
    QContextMenuEvent event(QContextMenuEvent::Keyboard, field->rect().center(),
        field->mapToGlobal(field->rect().center()));
    QApplication::sendEvent(field, &event);
    while (poll.isActive()) { QApplication::processEvents(); QThread::msleep(1); }
    QApplication::processEvents(); field->clearFocus(); QApplication::processEvents();
    return check(activated, "production reset menu activates");
  };
  if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.creation.create_deformer(DeformerKind::bend, CreationMode::child).ok &&
      editor_.timeline.set_default_interpolation(AnimationInterpolation::linear).ok, "fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto original = editor_.session.document(); const auto original_history = editor_.session.undo_size();
  canvas_->activate_move_tool(false); editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets);
  resize(1920, 1080); raise(); activateWindow(); sync_panels(); canvas_->fit_canvas(); QApplication::processEvents();
  const std::array properties{kBendStrength, kBendStart, kBendEnd, kBendAxis};
  std::array<QWidget*, 4> fields{};
  std::array<QWidget*, 4> surfaces{};
  for (std::size_t i = 0; i < fields.size(); ++i) {
    fields[i] = i < 3 ? static_cast<QWidget*>(canvas_->findChild<QDoubleSpinBox*>(
        QStringLiteral("canvasParameter%1").arg(i))) : canvas_->findChild<QComboBox*>("canvasBendAxis");
    if (!check(fields[i] && fields[i]->isVisible() && fields[i]->property("animatable").toBool(),
        "all four visible fields have authored animation bindings")) return false;
    surfaces[i] = i < 3 ? static_cast<QWidget*>(fields[i]->findChild<QLineEdit*>()) : fields[i];
    alt_click(surfaces[i]);
    if (!check(editor_.session.document().find_base_animation_track(owner, properties[i]) &&
        fields[i]->property("animationState").toString() == "key on current frame", "manual field keys and feedback")) return false;
  }
  const auto edit = [&](std::size_t i) {
    surfaces[i]->setFocus();
    if (auto* line = qobject_cast<QLineEdit*>(surfaces[i])) {
      static constexpr std::array values{60.0, .25, .75};
      line->selectAll(); key(line, 0, QString::number(values[i])); key(line, Qt::Key_Return);
    } else key(surfaces[i], Qt::Key_End);
    surfaces[i]->clearFocus(); QApplication::processEvents(); sync_panels();
    check(!editor_.session.transaction_active(), "ordinary canvas field edit commits");
  };
  check(editor_.timeline.set_current_frame(10).ok, "active-track frame"); sync_panels();
  for (std::size_t i = 0; i < fields.size(); ++i) {
    edit(i);
    const auto* track = editor_.session.document().find_base_animation_track(owner, properties[i]);
    check(track && track->keys.size() == 2 && *editor_.session.document().find_bend(owner) == *original.find_bend(owner),
        "ordinary tracked field edit keys without baking source");
  }
  const auto animated = editor_.session.document();
  const auto widgets = canvas_->findChildren<QWidget*>().size();
  for (const int frame : {0, 5, 10, 0, 10}) {
    check(editor_.timeline.set_current_frame(frame).ok, "sample frame"); sync_panels();
    const auto fresh = sampled_document_at_frame(animated, frame, 100, {owner});
    const auto* bend = fresh->find_bend(owner);
    const std::array values{bend->strength, bend->start, bend->end};
    for (std::size_t i = 0; i < values.size(); ++i)
      check(std::abs(static_cast<QDoubleSpinBox*>(fields[i])->value() - values[i]) < .001,
          "floating number shows the fresh sampled value");
    check(static_cast<QComboBox*>(fields[3])->currentIndex() == (bend->axis == BendAxis::horizontal ? 0 : 1) &&
        editor_.session.document() == animated && canvas_->findChildren<QWidget*>().size() == widgets,
        "Step axis and retained controls follow playback without source or widget growth");
  }
  Document decoded;
  check(DocumentCodec::decode(DocumentCodec::encode(animated), decoded).ok && decoded == animated,
      "canvas-authored keys persist");
  for (std::size_t i = 0; i < fields.size(); ++i) {
    if (!reset(surfaces[i])) return false;
    const auto reset_document = editor_.session.document();
    check(reset_document != animated && *reset_document.find_bend(owner) == *original.find_bend(owner) &&
        editor_.session.undo().ok && editor_.session.document() == animated && editor_.session.redo().ok &&
        editor_.session.document() == reset_document && editor_.session.undo().ok && editor_.session.document() == animated,
        "keyed default reset preserves base with independent exact undo/redo");
    sync_panels();
    const auto id = editor_.session.document().find_base_animation_track(owner, properties[i])->id;
    check(editor_.timeline.set_animation_track_enabled(id, false).ok && editor_.timeline.set_auto_key(true).ok, "disabled Auto Key fixture");
    sync_panels(); const auto disabled = *editor_.session.document().find_base_animation_track(id);
    edit(i);
    check(*editor_.session.document().find_base_animation_track(id) == disabled &&
        animation_base_value(editor_.session.document(), owner, properties[i]) != animation_base_value(original, owner, properties[i]),
        "disabled track edits base with retained keys even under Auto Key");
    check(editor_.session.undo().ok && editor_.session.undo().ok && editor_.session.document() == animated, "disabled edit and setting restore exactly");
    sync_panels();
  }
  auto* line = static_cast<QLineEdit*>(surfaces[0]);
  line->setFocus(); line->selectAll(); key(line, 0, "90"); key(line, Qt::Key_Escape);
  line->clearFocus(); QApplication::processEvents();
  check(editor_.session.document() == animated && !editor_.session.transaction_active(), "Escape restores canvas edit");
  while (editor_.session.undo_size() > original_history) if (!check(editor_.session.undo().ok, "restore unkeyed fixture")) return false;
  check(editor_.session.document() == original, "all manual keys and edits restore exactly"); sync_panels();
  for (std::size_t i = 0; i < fields.size(); ++i) {
    edit(i);
    check(editor_.session.document().find_base_animation_track(owner, properties[i]) &&
        *editor_.session.document().find_bend(owner) == *original.find_bend(owner), "Auto Key creates each missing channel without baking");
  }
  check(editor_.timeline.set_auto_key(false).ok, "restore Auto Key");
  // Rebinding the shared first field must not leave the Corner controller or
  // duplicate numeric callbacks attached when returning to Bend.
  canvas_->activate_corner_tool(); sync_panels(); canvas_->activate_move_tool(false); sync_panels();
  const auto before_rekey = editor_.session.document();
  alt_click(surfaces[0]);
  check(editor_.session.document() == before_rekey && fields[0]->property("animationState").toString() == "key on current frame",
      "tool switch retains the correct single animation binding");
  check(editor_.creation.create_rectangle().ok, "mixed selection source");
  const auto rectangle = *editor_.session.selection().primary;
  check(editor_.creation.create_deformer(DeformerKind::bend, CreationMode::child).ok, "mixed selection second Bend");
  const auto second = *editor_.session.selection().primary;
  check(editor_.properties.set_properties({{std::string(kBendStrength), 40.0}}).ok &&
      editor_.session.set_selection({owner, second, rectangle}, owner, false).ok, "heterogeneous selection"); sync_panels();
  check(fields[0]->property("vectoMixed").toBool(), "different Bend values show mixed feedback beside an ineligible object");
  alt_click(surfaces[0]);
  check(editor_.session.document().find_base_animation_track(owner, kBendStrength) &&
      editor_.session.document().find_base_animation_track(second, kBendStrength) &&
      !editor_.session.document().find_base_animation_track(rectangle, kBendStrength), "manual key targets the eligible Bend subset");
  const auto mixed = editor_.session.document(); const auto mixed_history = editor_.session.undo_size();
  line->setFocus(); line->selectAll(); key(line, 0, "75"); key(line, Qt::Key_Return);
  line->clearFocus(); QApplication::processEvents(); sync_panels();
  check(editor_.session.displayed_document().find_bend(owner)->strength == 75.0 &&
      editor_.session.displayed_document().find_bend(second)->strength == 75.0 &&
      *editor_.session.document().find_bend(owner) == *mixed.find_bend(owner) &&
      *editor_.session.document().find_bend(second) == *mixed.find_bend(second) &&
      editor_.session.undo_size() == mixed_history + 1 && editor_.session.undo().ok && editor_.session.document() == mixed,
      "heterogeneous canvas multi-edit keys eligible owners with one exact undo");
  return passed;
}

bool DesktopHarnessWindow::run_canvas_parameter_animation_smoke() {
  using namespace vecto::core;
  smoke_ = true;
  bool passed = true;
  QElapsedTimer smoke_clock; smoke_clock.start();
  const auto stage = [&](const char* name) {
    std::fprintf(stderr, "Canvas parameter animation [%.3f s]: %s\n", smoke_clock.elapsed() / 1000., name);
  };
  const auto check = [&](bool ok, const char* label) {
    if (!ok) { passed = false; std::fprintf(stderr, "Canvas parameter animation: %s\n", label); }
    return ok;
  };
  const auto wait = [](int ms, QEventLoop::ProcessEventsFlags flags = QEventLoop::AllEvents) {
    QElapsedTimer timer; timer.start();
    while (timer.elapsed() < ms) { QApplication::processEvents(flags); QThread::msleep(1); }
  };
  const auto mouse = [&](QEvent::Type type, QPointF point, Qt::MouseButton button,
                         Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
        type == QEvent::MouseMove ? Qt::NoButton : button,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : button, modifiers);
    QApplication::sendEvent(canvas_, &event);
  };
  const auto key = [](QWidget* target, int code, QString text = {}) {
    for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
      QKeyEvent event(type, code, Qt::NoModifier, text); QApplication::sendEvent(target, &event);
    }
  };
  const auto position = [&](std::size_t index) {
    const auto bounds = canvas_->primitive_parameter_handle_geometry(index);
    check(bounds.has_value(), "rendered parameter handle exists");
    return bounds ? QPointF(bounds->center()) : QPointF{};
  };
  const auto menu_command = [&](QPointF at, const char* name, QString state) {
    bool activated = false;
    QTimer poll; poll.setInterval(5); QElapsedTimer elapsed; elapsed.start();
    connect(&poll, &QTimer::timeout, this, [&] {
      auto* menu = canvas_->findChild<QMenu*>(QStringLiteral("parameterHandleMenu"));
      if (elapsed.elapsed() > 3000) {
        poll.stop(); if (auto* popup = QApplication::activePopupWidget()) popup->close(); return;
      }
      if (!menu || !menu->isVisible()) return;
      auto* status = menu->findChild<QLabel*>(QStringLiteral("parameterHandleAnimationState"));
      check(status && status->property("animationState").toString() == state,
          "handle menu uses shared current/between/disabled/mixed feedback");
      auto* action = menu->findChild<QAction*>(QString::fromLatin1(name));
      if (!check(action && action->isEnabled(), "production handle menu action is eligible")) {
        poll.stop(); menu->close(); return;
      }
      connect(action, &QAction::triggered, &poll, [&] { activated = true; poll.stop(); });
      menu->setActiveAction(action); key(menu, Qt::Key_Return);
      // Complete native popup focus restoration before its queued field command.
      key(menu, Qt::Key_Escape);
    });
    poll.start(); mouse(QEvent::MouseButtonPress, at, Qt::RightButton);
    mouse(QEvent::MouseButtonRelease, at, Qt::RightButton);
    while (poll.isActive()) { QApplication::processEvents(); QThread::msleep(1); }
    wait(20);
    check(!editor_.session.transaction_active(), "popup command leaves no live edit transaction");
    return check(activated, "real popup activates and restores focus");
  };
  const auto alt_key = [&](QPointF at) {
    mouse(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::AltModifier);
    mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::AltModifier); wait(20);
  };
  const auto drag = [&](QPointF from, QPointF delta, bool cancel = false) {
    mouse(QEvent::MouseButtonPress, from, Qt::LeftButton);
    for (int i = 1; i <= 8; ++i) mouse(QEvent::MouseMove, from + delta * (i / 8.0), Qt::LeftButton);
    // Keep native cursor-warp/motion events out of this synthetic gesture while
    // allowing its coalesced preview and painting to run. Deliver them after release.
    wait(40, QEventLoop::ExcludeUserInputEvents);
    check(editor_.session.transaction_active(), "native handle previews one transaction");
    if (cancel) key(canvas_, Qt::Key_Escape);
    mouse(QEvent::MouseButtonRelease, from + delta, Qt::LeftButton); wait(25); sync_panels();
    check(!editor_.session.transaction_active(), "native handle finishes transaction");
  };
  const auto prepare = [&] {
    canvas_->activate_move_tool(false); editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets);
    sync_panels(); canvas_->fit_canvas(); wait(80);
  };
  resize(1920, 1080); raise(); activateWindow();
  if (QApplication::arguments().contains(QStringLiteral("--stroke-controls-only"))) {
#include "stroke_quick_width_animation_smoke.inc"
    return passed;
  }
  const bool radial_only = QApplication::arguments().contains(QStringLiteral("--radial-blur-only"));
  const bool lens_only = QApplication::arguments().contains(QStringLiteral("--lens-distortion-only"));
  const bool swirl_only = QApplication::arguments().contains(QStringLiteral("--swirl-only"));
  const bool width_only = QApplication::arguments().contains(QStringLiteral("--stroke-width-handles-only"));
  if (width_only || (!radial_only && !lens_only && !swirl_only && !QApplication::arguments().contains(QStringLiteral("--kaleidoscope-only")) &&
      !QApplication::arguments().contains(QStringLiteral("--field-handles-only")))) {
#include "canvas_stroke_width_animation_checks.inc"
  }
  if (width_only) return passed;
  if (!QApplication::arguments().contains(QStringLiteral("--kaleidoscope-only")) && !radial_only && !lens_only && !swirl_only) {
    stage("Field handles");
#include "canvas_field_animation_checks.inc"
#include "canvas_graph_field_animation_checks.inc"
  }
  if (QApplication::arguments().contains(QStringLiteral("--field-handles-only"))) return passed;
  stage("FX center handles");
#include "canvas_effect_center_checks.inc"
  if (QApplication::arguments().contains(QStringLiteral("--kaleidoscope-only")) || radial_only || lens_only || swirl_only) return passed;
  stage("Primitive handles");
  if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.timeline.set_default_interpolation(AnimationInterpolation::linear).ok, "rectangle fixture")) return false;
  prepare();
  const auto owner = *editor_.session.selection().primary;
  const auto original = *editor_.session.document().find_primitive(owner);
  if (!menu_command(position(0), "parameterHandleSetKey", "not animated")) return false;
  check(editor_.session.document().find_base_animation_track(owner, kPrimitiveWidth) &&
      editor_.session.document().base_animation_tracks().size() == 1, "width context keys only width");
  check(editor_.timeline.set_current_frame(10).ok, "active-track frame"); sync_panels();
  const auto keyed = editor_.session.document(); const auto history = editor_.session.undo_size();
  drag(position(0), {45, 0});
  auto animated = editor_.session.document();
  const auto* width_track = animated.find_base_animation_track(owner, kPrimitiveWidth);
  if (!check(width_track && width_track->keys.size() == 2 &&
      *animated.find_primitive(owner) == original && editor_.session.undo_size() == history + 1,
      "active handle edit keys sampled width, preserves source, and commits once")) return false;
  const auto track_id = width_track->id;
  check(editor_.session.undo().ok && editor_.session.document() == keyed && editor_.session.redo().ok && editor_.session.document() == animated,
      "native keyed drag restores exact undo/redo"); sync_panels();
  drag(position(0), {30, 0}, true);
  check(editor_.session.document() == animated, "Escape restores keyed handle preview");
  check(editor_.timeline.set_current_frame(0).ok && editor_.timeline.add_or_update_keys({std::string(kTransformPositionX)}).ok &&
      editor_.timeline.set_current_frame(10).ok && editor_.properties.set_properties({{std::string(kTransformPositionX),
          original.transform.position.x + 40.0}}).ok, "sampled transform fixture");
  animated = editor_.session.document(); sync_panels();
  const auto widgets = canvas_->findChildren<QWidget*>().size();
  for (const int frame : {0, 5, 10, 5}) {
    check(editor_.timeline.set_current_frame(frame).ok, "sample frame"); sync_panels();
    const auto fresh = sampled_document_at_frame(animated, frame, 100, {owner});
    const auto* rectangle = fresh->find_primitive(owner);
    // The width handle lies on the right edge in local coordinates.
    const auto expected = canvas_->view_point_for_world(transform_point(*fresh->world_matrix(owner),
        {rectangle->width * .5, 0.0}));
    check(QLineF(position(0), expected).length() < 1.5 && editor_.session.document() == animated &&
        canvas_->findChildren<QWidget*>().size() == widgets,
        "rendered and hit-test handle follows fresh sampled geometry without widget/source growth");
  }
  if (!menu_command(position(0), "parameterHandleReset", "animated; no key on current frame")) return false;
  const auto reset = editor_.session.document();
  check(editor_.session.displayed_document().find_primitive(owner)->width == 320.0 &&
      *reset.find_primitive(owner) == original && editor_.session.undo().ok && editor_.session.document() == animated &&
      editor_.session.redo().ok && editor_.session.document() == reset && editor_.session.undo().ok,
      "context reset keys the control default with exact history and unchanged base"); sync_panels();
  check(editor_.timeline.set_animation_track_enabled(track_id, false).ok && editor_.timeline.set_auto_key(true).ok,
      "disabled Auto Key fixture"); sync_panels();
  const auto disabled = *editor_.session.document().find_base_animation_track(track_id);
  drag(position(0), {25, 0});
  check(*editor_.session.document().find_base_animation_track(track_id) == disabled &&
      editor_.session.document().find_primitive(owner)->width != original.width,
      "disabled handle edits base and retains keys even with Auto Key enabled");
  if (!menu_command(position(0), "parameterHandleReset", "animation track disabled")) return false;
  check(editor_.session.document().find_primitive(owner)->width == 320.0 &&
      *editor_.session.document().find_base_animation_track(track_id) == disabled, "disabled reset preserves retained track");
  drag(position(1), {0, 25});
  check(editor_.session.document().find_base_animation_track(owner, kPrimitiveHeight) &&
      editor_.session.document().find_primitive(owner)->height == original.height,
      "Auto Key on an untracked native handle preserves base");
  Document decoded;
  check(DocumentCodec::decode(DocumentCodec::encode(editor_.session.document()), decoded).ok && decoded == editor_.session.document(),
      "canvas keys and disabled state persist exactly");

  // Exceptional handle orders and coupled edits must key exactly their drag channels.
  const auto exceptional = [&](auto create, std::size_t index, std::vector<std::string_view> properties) {
    check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok && (editor_.creation.*create)(CreationMode::normal).ok,
        "primitive fixture"); prepare();
    const auto id = *editor_.session.selection().primary;
    alt_key(position(index));
    check(editor_.session.document().base_animation_tracks().size() == properties.size(), "Alt handle keys exact channel set");
    for (const auto property : properties)
      check(editor_.session.document().find_base_animation_track(id, property), "Alt handle keys its drag property");
    const auto before = editor_.session.document();
    check(editor_.timeline.set_current_frame(10).ok, "primitive active frame"); sync_panels();
    drag(position(index), {32, 18});
    for (const auto property : properties) {
      const auto* track = editor_.session.document().find_base_animation_track(id, property);
      check(track && track->keys.size() == 2, "ordinary primitive handle edits enabled channels");
    }
    check(*editor_.session.document().find_primitive(id) == *before.find_primitive(id), "compound handle preserves authored primitive");
    if (!menu_command(position(index), "parameterHandleReset", "key on current frame")) return;
    check(*editor_.session.document().find_primitive(id) == *before.find_primitive(id), "primitive default reset preserves base");
    menu_command(position(index), "parameterHandleClearKey", "key on current frame");
    menu_command(position(index), "parameterHandleClearTrack", "animated; no key on current frame");
    check(editor_.session.document().base_animation_tracks().empty(), "clear handle track covers exactly the coupled channels");
  };
  exceptional(&CreationCommands::create_circle, 2, {kPrimitiveWidth, kPrimitiveHeight});
  exceptional(&CreationCommands::create_star, 4, {kPrimitivePointCount});
  exceptional(&CreationCommands::create_polygon, 2, {kPrimitivePointCount});
  exceptional(&CreationCommands::create_speech_bubble, 3, {kPrimitiveSkew, kPrimitiveTopWidth});

  if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.properties.set_properties({{std::string(kTransformRotation), 25.0},
                             {std::string(kTransformScaleX), 1.5}}).ok, "pivot fixture")) return false;
  const auto pivot_owner = *editor_.session.selection().primary;
  const auto pivot_base = *editor_.session.document().find_primitive(pivot_owner);
  editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::transform_box); sync_panels(); canvas_->fit_canvas(); wait(80);
  const auto pivot_position = [&] {
    const auto& document = editor_.session.displayed_document();
    return canvas_->view_point_for_world(transform_point(*document.world_matrix(pivot_owner),
        document.transform_of(pivot_owner)->origin));
  };
  // A pending production field edit must publish separately before the popup key.
  attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->transform_attributes()); sync_panels();
  auto* field = attributes_panel_->transform_attributes()->findChild<QDoubleSpinBox*>(QStringLiteral("transform.position.x"));
  auto* line = field ? field->findChild<QLineEdit*>() : nullptr;
  if (!check(line, "production Position field exists")) return false;
  const auto pending_history = editor_.session.undo_size(); const auto pending_base = editor_.session.document();
  line->setFocus(); line->selectAll(); key(line, 0, QStringLiteral("125"));
  if (!menu_command(pivot_position(), "parameterHandleSetKey", "not animated")) return false;
  check(editor_.session.undo_size() == pending_history + 2 && editor_.session.document().transform_of(pivot_owner)->position.x == 125.0 &&
      editor_.session.undo().ok && editor_.session.document().base_animation_tracks().empty() && editor_.session.undo().ok && editor_.session.document() == pending_base,
      "pending field and pivot popup key are separate exact history entries"); sync_panels();
  alt_key(pivot_position());
  check(editor_.session.document().base_animation_tracks().size() == 4, "pivot keys origin and compensating position together");
  check(editor_.timeline.set_current_frame(10).ok, "pivot frame"); sync_panels();
  const auto world_before = *editor_.session.displayed_document().world_matrix(pivot_owner);
  drag(pivot_position(), {32, 22});
  const auto pivot_animated = editor_.session.document();
  const auto world_after = *editor_.session.displayed_document().world_matrix(pivot_owner);
  const auto a = transform_point(world_before, {80, 50}), b = transform_point(world_after, {80, 50});
  check(std::hypot(a.x - b.x, a.y - b.y) < 1e-6 &&
      *pivot_animated.find_primitive(pivot_owner) == pivot_base, "animated pivot preserves sampled geometry and authored intent");
  if (!menu_command(pivot_position(), "parameterHandleReset", "key on current frame")) return false;
  const auto* transform = editor_.session.displayed_document().transform_of(pivot_owner);
  const auto c = transform_point(*editor_.session.displayed_document().world_matrix(pivot_owner), {80, 50});
  check(transform->origin == Point{} && std::hypot(a.x - c.x, a.y - c.y) < 1e-6 &&
      editor_.session.undo().ok && editor_.session.document() == pivot_animated && editor_.session.redo().ok,
       "pivot reset keys zero origin with sampled position compensation and exact undo/redo");
#include "canvas_deformer_animation_checks.inc"
#include "canvas_distribution_animation_checks.inc"
  return passed;
}

}  // namespace vecto_desktop
