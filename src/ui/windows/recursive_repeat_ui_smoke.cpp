#include "desktop_harness_window.hpp"
#include "attribute_tooltips.hpp"
#include <QtGui/QKeyEvent>
#include <QtGui/QHelpEvent>
#include <QtGui/QTextDocument>
#include <QtWidgets/QToolTip>

namespace vecto_desktop {
bool DesktopHarnessWindow::run_recursive_repeat_ui_smoke() {
  using namespace vecto::core;
  const auto check = [](bool ok, const char* message) {
    if (!ok) qWarning("Recursive Repeat canvas: %s", message);
    return ok;
  };
  if (!check(editor_.creation.create_rectangle().ok, "create source")) return false;
  editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets);
  canvas_->activate_move_tool();
  workspace_.right_dock_width = 480; workspace_.right_dock_collapsed = false;
  workspace_.active_panel = vecto::application::Panel::attributes;
  workspace_.object_manager_tab_active = false;
  apply_layout(); sync_panels();
  auto* add = findChild<QAction*>(QStringLiteral("AppearanceAddRecursiveRepeat"));
  if (!check(add, "production Deform menu command")) return false;
  add->trigger(); sync_panels(); QApplication::processEvents();
  for (int i = 0; i < attributes_panel_->tabs()->count(); ++i)
    if (attributes_panel_->tabs()->tabText(i) == QStringLiteral("Appearance")) attributes_panel_->tabs()->setCurrentIndex(i);
  attributes_panel_->appearance_attributes()->refresh(); QApplication::processEvents();
  if (!check(editor_.session.selected_effect().has_value(), "new effect selection")) return false;
  const auto target = *editor_.session.selected_effect();
  const auto settings = [&](bool sampled = false) {
    const auto& doc = sampled ? editor_.session.displayed_document() : editor_.session.document();
    return std::ranges::find(*doc.effects.effect_entries(target.definition, target.effect), target.effect, &EffectEntry::id)->recursive_repeat;
  };
  const auto refresh = [&] { sync_panels(); QApplication::processEvents(); };
  auto* mode = findChild<QComboBox*>(QStringLiteral("recursive_repeat.mode"));
  if (!check(mode && mode->count() == 6 && settings().mode == RecursiveRepeatMode::continuous_droste &&
      !canvas_->effect_parameter_handle_geometry(0), "all modes are available with Continuous Droste as default")) return false;
  mode->setCurrentIndex(int(RecursiveRepeatMode::continuous_droste)); refresh();
  for (const auto& property : recursive_properties()) {
    if (recursive_field_sampling(property,settings()) != RecursiveFieldSampling::spatial) continue;
    const auto name = QString::fromUtf8(property.id.data(),qsizetype(property.id.size()));
    auto* field = findChild<QDoubleSpinBox*>(name);
    if (!check(field && field->isVisible() && field->property("animatable").toBool(), "animated continuous band controls")) return false;
    auto* line = field->findChild<QLineEdit*>();
    if (!check(line != nullptr, "radius numeric editor")) return false;
    auto* field_button = field->findChild<QWidget*>(QStringLiteral("attributeFieldButton"));
    if (!check(field_button && field_button->isVisible(), "continuous control exposes the shared Field assignment button")) return false;
    const auto expected = vecto::ui::windows::attribute_tooltip(QStringLiteral("effect.item.")+name);
    if (!check(!expected.isEmpty(), "continuous control has authored help")) return false;
    for (auto* widget : {static_cast<QWidget*>(field), static_cast<QWidget*>(line)}) {
      QHelpEvent hover(QEvent::ToolTip, widget->rect().center(), widget->mapToGlobal(widget->rect().center()));
      QApplication::sendEvent(widget, &hover); QApplication::processEvents();
      QTextDocument tooltip; tooltip.setHtml(QToolTip::text());
      if (!check(tooltip.toPlainText().contains(expected), "continuous hover delivers authored help on field and editor")) return false;
      QToolTip::hideText();
    }
  }
  for (const auto* id : {"recursive_repeat.mode", "recursive_repeat.spiral_direction", "recursive_repeat.order"}) {
    auto* field = findChild<QComboBox*>(QString::fromLatin1(id));
    if (!check(field && field->isVisible(), "continuous mode, direction and gradient order controls")) return false;
    QHelpEvent hover(QEvent::ToolTip, field->rect().center(), field->mapToGlobal(field->rect().center()));
    QApplication::sendEvent(field, &hover); QApplication::processEvents();
    QTextDocument tooltip; tooltip.setHtml(QToolTip::text());
    const auto expected = vecto::ui::windows::attribute_tooltip(QStringLiteral("effect.item.")+QString::fromLatin1(id));
    if (!check(!expected.isEmpty() && tooltip.toPlainText().contains(expected), "continuous dropdown hover delivers authored help")) return false;
    QToolTip::hideText();
  }
  mode->setCurrentIndex(int(RecursiveRepeatMode::two_pole)); refresh();
  if (!check(settings().mode == RecursiveRepeatMode::two_pole && canvas_->effect_parameter_handle_geometry(0) &&
      canvas_->effect_parameter_handle_geometry(1) && !canvas_->effect_parameter_handle_geometry(2), "two focal handles")) return false;
  for (const auto* name : {"recursive_repeat.pole_a_x", "recursive_repeat.pole_a_y", "recursive_repeat.pole_b_x", "recursive_repeat.pole_b_y"}) {
    auto* field = findChild<QDoubleSpinBox*>(QString::fromLatin1(name));
    if (!check(field && field->isVisible() && field->property("animatable").toBool(), "animated production pole controls")) return false;
  }
  const auto mouse = [&](QEvent::Type type, QPointF point, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                         Qt::MouseButton button = Qt::LeftButton) {
    QMouseEvent event(type, point, canvas_->mapToGlobal(point.toPoint()),
        type == QEvent::MouseMove ? Qt::NoButton : button,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : button, modifiers);
    QApplication::sendEvent(canvas_, &event);
  };
  const auto drag = [&](std::size_t index, QPointF delta, bool commit = true) {
    const auto geometry = canvas_->effect_parameter_handle_geometry(index);
    if (!geometry) return false;
    const QPointF start = geometry->center(), end = start + delta;
    mouse(QEvent::MouseButtonPress, start); mouse(QEvent::MouseMove, end);
    const bool preview = editor_.session.transaction_active();
    if (!commit) {
      QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &escape);
    }
    mouse(QEvent::MouseButtonRelease, end); refresh(); return preview;
  };
  for (std::size_t index = 0; index < 2; ++index) {
    const auto before = editor_.session.document(); const auto base = settings(); const auto undo = editor_.session.undo_size();
    if (!check(drag(index, {16, 12}), "live focal-point preview")) return false;
    const auto after = editor_.session.document(); const auto value = settings();
    const bool isolated = index == 0 ? value.pole_a_x != base.pole_a_x && value.pole_a_y != base.pole_a_y &&
        value.pole_b_x == base.pole_b_x && value.pole_b_y == base.pole_b_y :
        value.pole_b_x != base.pole_b_x && value.pole_b_y != base.pole_b_y &&
        value.pole_a_x == base.pole_a_x && value.pole_a_y == base.pole_a_y;
    if (!check(isolated && editor_.session.undo_size() == undo + 1 && !editor_.session.transaction_active() &&
        editor_.session.undo().ok && editor_.session.document() == before && editor_.session.redo().ok &&
        editor_.session.document() == after && editor_.session.undo().ok, "independent handles with exact one-step undo/redo")) return false;
    refresh();
    if (!check(drag(index, {12, -9}, false) && editor_.session.document() == before &&
        editor_.session.undo_size() == undo && !editor_.session.transaction_active(), "Escape restores the focal point")) return false;
  }
  const auto property = [&](std::string_view name) { return effect_animation_property(target.effect, name); };
  const auto track = [&](std::string_view name) { return editor_.session.document().find_base_animation_track(target.definition, property(name)); };
  const auto base = settings(); const auto point = canvas_->effect_parameter_handle_geometry(0)->center();
  mouse(QEvent::MouseButtonPress, point, Qt::AltModifier); mouse(QEvent::MouseButtonRelease, point, Qt::AltModifier); refresh();
  if (!check(track("recursive_repeat.pole_a_x") && track("recursive_repeat.pole_a_y") && settings() == base,
      "canvas Alt-click keys Pole A without changing intent")) return false;
  if (!editor_.timeline.set_current_frame(10).ok) return false;
  refresh();
  if (!check(drag(0, {18, 0}) && settings() == base && settings(true).pole_a_x != base.pole_a_x &&
      settings(true).pole_a_y == base.pole_a_y && track("recursive_repeat.pole_a_x")->keys.size() == 2 &&
      track("recursive_repeat.pole_a_y")->keys.size() == 1, "active-track drag preserves base and untouched axes")) return false;
  if (!editor_.timeline.set_auto_key(true).ok) return false;
  if (!check(drag(1, {-16, 0}) && settings() == base && track("recursive_repeat.pole_b_x") &&
      !track("recursive_repeat.pole_b_y"), "Auto Key creates only the changed Pole B channel")) return false;
  if (!editor_.timeline.set_auto_key(false).ok) return false;
  const auto menu_command = [&](const char* name) {
    bool triggered{};
    QTimer::singleShot(0, [&] {
      for (auto* widget : QApplication::topLevelWidgets()) if (auto* menu = qobject_cast<QMenu*>(widget);
          menu && menu->isVisible() && menu->objectName() == QStringLiteral("parameterHandleMenu")) {
        for (auto* action : menu->actions()) if (action->objectName() == QString::fromLatin1(name) && action->isEnabled()) {
          triggered = true; action->trigger(); break;
        }
        menu->close();
      }
    });
    const auto local = canvas_->effect_parameter_handle_geometry(1)->center();
    mouse(QEvent::MouseButtonPress, local, Qt::NoModifier, Qt::RightButton);
    mouse(QEvent::MouseButtonRelease, local, Qt::NoModifier, Qt::RightButton);
    refresh(); return triggered;
  };
  const auto pole_a = settings(true).pole_a_x;
  if (!check(menu_command("parameterHandleSetKey") && track("recursive_repeat.pole_b_y"), "Pole B context keying")) return false;
  if (!check(menu_command("parameterHandleReset") && settings() == base && settings(true).pole_b_x == base.pole_b_x &&
      settings(true).pole_b_y == base.pole_b_y && settings(true).pole_a_x == pole_a, "Pole B reset edits its active keys only")) return false;
  const auto disabled = track("recursive_repeat.pole_a_x")->id;
  const auto keys = track("recursive_repeat.pole_a_x")->keys;
  if (!editor_.timeline.set_animation_track_enabled(disabled, false).ok) return false;
  refresh();
  if (!check(drag(0, {12, 0}) && settings().pole_a_x != base.pole_a_x &&
      track("recursive_repeat.pole_a_x")->keys == keys && settings().pole_b_x == base.pole_b_x,
      "disabled-track canvas edit changes the authored base and preserves keys")) return false;
  return true;
}
}
