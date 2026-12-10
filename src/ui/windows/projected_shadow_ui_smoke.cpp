#include "desktop_harness_window.hpp"

namespace vecto_desktop {

bool DesktopHarnessWindow::run_projected_shadow_ui_smoke() {
  using namespace vecto::core;
  const auto check = [](bool ok, const char* text) {
    if (!ok) qWarning("Projected Shadow UI: %s", text);
    return ok;
  };
  if (!check(editor_.creation.create_rectangle().ok, "create source")) return false;
  editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets);
  canvas_->activate_move_tool();
  workspace_.right_dock_width = 480;
  workspace_.right_dock_collapsed = false;
  workspace_.active_panel = vecto::application::Panel::attributes;
  workspace_.object_manager_tab_active = false;
  apply_layout();
  sync_panels();
  auto* add = findChild<QAction*>(QStringLiteral("AppearanceAddProjectedShadow"));
  if (!check(add, "Light & Shadow menu entry")) return false;
  add->trigger(); sync_panels(); QApplication::processEvents();
  for (int i = 0; i < attributes_panel_->tabs()->count(); ++i)
    if (attributes_panel_->tabs()->tabText(i) == QStringLiteral("Appearance")) attributes_panel_->tabs()->setCurrentIndex(i);
  attributes_panel_->appearance_attributes()->refresh(); QApplication::processEvents();
  const auto selected = editor_.session.selected_effect();
  if (!check(selected.has_value(), "effect selected after creation")) return false;
  const auto target = *selected;
  const auto intent = [&]() -> EffectEntry {
    return *std::ranges::find(*editor_.session.document().effects.effect_entries(target.definition, target.effect), target.effect, &EffectEntry::id);
  };
  if (!check(intent().type == EffectType::projected_shadow, "production add command")) return false;
  auto* reach = findChild<QDoubleSpinBox*>(QStringLiteral("EffectProjectedReach"));
  auto* flip = findChild<QCheckBox*>(QStringLiteral("EffectProjectedFlipX"));
  auto* perspective = findChild<QCheckBox*>(QStringLiteral("EffectProjectedPerspective"));
  auto* silhouette = findChild<QCheckBox*>(QStringLiteral("EffectProjectedSilhouette"));
  auto* anchor_x = findChild<QDoubleSpinBox*>(QStringLiteral("EffectProjectedAnchorX"));
  auto* anchor_y = findChild<QDoubleSpinBox*>(QStringLiteral("EffectProjectedAnchorY"));
  auto* edge = findChild<QComboBox*>(QStringLiteral("EffectProjectedSourceEdge"));
  if (!check(reach && flip && perspective && edge && silhouette && anchor_x && anchor_y &&
      !silhouette->isChecked() && silhouette->property("animatable").toBool() && !perspective->isChecked() &&
      canvas_->effect_parameter_handle_geometry(4) && !canvas_->effect_parameter_handle_geometry(5),
      "five canvas handles including independent rotation; perspective off")) return false;
  for (const auto* name : {"EffectProjectedLightX", "EffectProjectedLightY", "EffectProjectedAnchorX",
      "EffectProjectedAnchorY", "EffectProjectedReach", "EffectProjectedSpreadAngle", "EffectProjectedSeparation",
      "EffectProjectedRotation"}) {
    auto* field = findChild<QDoubleSpinBox*>(QString::fromLatin1(name));
    if (!check(field && field->property("scrubbableNumeric").toBool() &&
        field->property("animatable").toBool() && field->property("animationState").isValid(), name)) return false;
  }
  QLineEdit* line{};
  for (auto* candidate : reach->findChildren<QLineEdit*>())
    if (dynamic_cast<vecto::ui::NumericLineEdit*>(candidate)) line = candidate;
  if (!check(line, "production scrub input")) return false;
  for (auto* parent = reach->parentWidget(); parent; parent = parent->parentWidget())
    if (auto* scroll = qobject_cast<QScrollArea*>(parent)) scroll->ensureWidgetVisible(reach);
  QApplication::processEvents();
  if (!check(line->isEnabled() && reach->isVisible(), "scrub field is visible and enabled")) return false;
  const auto scrub = [&](bool commit) {
    line->setFocus(Qt::MouseFocusReason);
    const QPoint start{15, line->height() / 3}, end = start + QPoint{20, 0};
    QMouseEvent press(QEvent::MouseButtonPress, start, line->mapToGlobal(start),
        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(line, &press);
    QMouseEvent move(QEvent::MouseMove, end, line->mapToGlobal(end),
        Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(line, &move);
    if (commit) {
      QMouseEvent release(QEvent::MouseButtonRelease, end, line->mapToGlobal(end),
          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(line, &release);
    } else {
      QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
      QApplication::sendEvent(line, &escape);
      QMouseEvent release(QEvent::MouseButtonRelease, end, line->mapToGlobal(end),
          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(line, &release);
    }
  };
  const auto before_scrub = editor_.session.document(); const auto history = editor_.session.undo_size();
  scrub(false);
  if (!check(editor_.session.document() == before_scrub && !editor_.session.transaction_active(), "Escape restores scrub")) return false;
  sync_panels(); scrub(true);
  if (!check(intent().projected_length != 200, "scrub changes reach") ||
      !check(editor_.session.undo_size() == history + 1, "scrub commits one undo") ||
      !check(editor_.session.undo().ok && editor_.session.document() == before_scrub, "scrub undo restores intent")) return false;
  sync_panels();
  perspective->click(); sync_panels();
  if (!check(intent().projected_perspective && canvas_->effect_parameter_handle_geometry(4) &&
      !canvas_->effect_parameter_handle_geometry(5), "perspective uses the same unified light handle")) return false;
  for (const bool silhouette_mode : {false, true}) {
    if (silhouette_mode) {
      const auto before = editor_.session.document(); const auto undo = editor_.session.undo_size();
      silhouette->click(); sync_panels();
      const auto after = editor_.session.document();
      if (!check(intent().projected_silhouette && intent().projected_anchor_x == .5 &&
          intent().projected_anchor_y == 1 && editor_.session.undo_size() == undo + 1 &&
          editor_.session.undo().ok && editor_.session.document() == before && editor_.session.redo().ok && editor_.session.document() == after,
          "silhouette mode preserves anchor intent and undoes/redoes atomically")) return false;
      sync_panels();
    }
    if (!check(anchor_x->isVisible() != silhouette_mode && anchor_y->isVisible() != silhouette_mode &&
        edge->isVisible() != silhouette_mode, "anchor and source-edge controls follow silhouette mode")) return false;
    for (std::size_t i = 0; i < 5; ++i) {
      const auto geometry = canvas_->effect_parameter_handle_geometry(i);
      if (silhouette_mode && i == 1) {
        if (!check(!geometry, "silhouette anchor handle is hidden")) return false;
        continue;
      }
      if (!check(geometry.has_value(), "projected handle geometry")) return false;
      const auto before = editor_.session.document(); const auto undo = editor_.session.undo_size();
      const QPointF start = geometry->center(), end = start + QPointF{16, 12};
      QMouseEvent press(QEvent::MouseButtonPress, start, canvas_->mapToGlobal(start.toPoint()),
          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QMouseEvent move(QEvent::MouseMove, end, canvas_->mapToGlobal(end.toPoint()),
          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QMouseEvent release(QEvent::MouseButtonRelease, end, canvas_->mapToGlobal(end.toPoint()),
          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(canvas_, &press); QApplication::sendEvent(canvas_, &move);
      QApplication::sendEvent(canvas_, &release);
      if (!check(editor_.session.document() != before && editor_.session.undo_size() == undo + 1 &&
          !editor_.session.transaction_active() && editor_.session.undo().ok && editor_.session.document() == before,
          "each canvas handle edits in one undo")) return false;
      sync_panels();
    }
  }
  silhouette->click(); sync_panels();
  // Exercise shared Alt-click keying and ordinary active-track edits on the
  // actual production checkbox, including field feedback and default reset.
  const auto point = silhouette->rect().center();
  for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
    QMouseEvent event(type, point, silhouette->mapToGlobal(point), Qt::LeftButton,
        type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::AltModifier);
    QApplication::sendEvent(silhouette, &event);
  }
  const auto property = effect_animation_property(target.effect, "projected_silhouette");
  const auto* track = editor_.session.document().find_base_animation_track(target.definition, property);
  if (!check(track && track->keys.size() == 1 && !intent().projected_silhouette,
      "Alt-click keys without toggling authored Silhouette")) return false;
  if (!editor_.timeline.set_current_frame(10).ok) return false;
  sync_panels(); silhouette->click(); sync_panels();
  if (!check(silhouette->isChecked() && !intent().projected_silhouette &&
      silhouette->property("animationState").toString() == QStringLiteral("key on current frame"),
      "active-track edit samples and updates feedback without baking base")) return false;
  const auto widget_count = attributes_panel_->appearance_attributes()->findChildren<QWidget*>().size();
  for (int i = 0; i < 30; ++i) {
    const bool enabled = i % 2 != 0;
    if (!editor_.timeline.set_current_frame(enabled ? 10 : 0).ok) return false;
    sync_panels(); // Deliberately do not drain DeferredDelete between sampled refreshes.
    if (!check(findChild<QCheckBox*>(QStringLiteral("EffectProjectedSilhouette")) == silhouette &&
        findChild<QDoubleSpinBox*>(QStringLiteral("EffectProjectedAnchorX")) == anchor_x &&
        attributes_panel_->appearance_attributes()->findChildren<QWidget*>().size() == widget_count &&
        silhouette->isChecked() == enabled && anchor_x->isVisible() != enabled && edge->isVisible() != enabled &&
        canvas_->effect_parameter_handle_geometry(1).has_value() != enabled,
        "sampled mode refresh retains widgets, bounded counts and conditional controls")) return false;
  }
  bool reset{};
  QTimer::singleShot(0, [&] {
    for (auto* widget : QApplication::topLevelWidgets())
      if (auto* menu = qobject_cast<QMenu*>(widget); menu && menu->isVisible()) {
        for (auto* action : menu->actions()) if (action->objectName() == QStringLiteral("resetToDefault")) {
          reset = true; action->trigger(); break;
        }
        menu->close();
      }
  });
  QContextMenuEvent context(QContextMenuEvent::Keyboard, point, silhouette->mapToGlobal(point));
  QApplication::sendEvent(silhouette, &context);
  QApplication::processEvents(); // Shared field commands run after popup focus restoration.
  sync_panels();
  track = editor_.session.document().find_base_animation_track(target.definition, property);
  return check(reset, "context menu offers mode reset") &&
      check(!silhouette->isChecked(), "context reset samples the default mode") &&
      check(anchor_x->isVisible() && edge->isVisible(), "context reset restores anchor controls") &&
      check(track && track->keys.size() == 2 && track->keys.back().interpolation == AnimationInterpolation::step,
          "context reset updates discrete mode key");
}

}  // namespace vecto_desktop
