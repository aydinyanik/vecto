#include "desktop_harness_window.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"

#include <QtWidgets/QAbstractButton>

namespace vecto_desktop {

bool DesktopHarnessWindow::run_canvas_context_menu_smoke() {
  smoke_ = true;
  bool passed = true;
  const auto check = [&](bool ok, const char* message) {
    if (!ok) { passed = false; std::fprintf(stderr, "Canvas menu: %s\n", message); }
    return ok;
  };
  // Exercise the production Create entry, including the modifier state read at activation.
  auto* create_menu = findChild<QMenu*>(QStringLiteral("CreateMenu"));
  auto* layer_action = create_menu ? create_menu->findChild<QAction*>(QStringLiteral("CreateLayer3D")) : nullptr;
  auto* camera_menu = layer_action ? qobject_cast<QMenu*>(layer_action->parent()) : nullptr;
  if (!check(layer_action && layer_action->isEnabled() && camera_menu &&
             camera_menu->title() == QStringLiteral("Camera / 3D") &&
             layer_action->text() == QStringLiteral("3D Layer"), "3D Layer creation entry is enabled")) return false;
  const auto saved_theme = vecto::ui::windows::ui_theme();
  for (const auto& theme : vecto::ui::windows::ui_themes) {
    (void)vecto::ui::windows::set_ui_theme(theme.theme);
    const auto retained_icon = layer_action->icon().pixmap({18, 18}).toImage();
    check(!retained_icon.isNull() && retained_icon ==
          vecto::ui::windows::ui_icon(u"layers", {18, 18}).pixmap({18, 18}).toImage(),
          "3D Layer retains the shared layers icon through every live theme switch");
  }
  (void)vecto::ui::windows::set_ui_theme(saved_theme);
  for (const auto modifier : {Qt::NoModifier, Qt::AltModifier, Qt::ShiftModifier, Qt::ControlModifier}) {
    if (!check(editor_.session.new_document().ok && editor_.creation.create_group().ok,
               "3D Layer creation fixture")) return false;
    const auto source = *editor_.session.selection().primary;
    const auto source_document = editor_.session.document();
    const auto source_selection = editor_.session.selection();
    const auto source_history = editor_.session.undo_size();
    // Sending an ordinary key event sets QApplication's modifier state without opening a popup.
    QKeyEvent held(QEvent::KeyPress, Qt::Key_unknown, modifier);
    QApplication::sendEvent(camera_menu, &held);
    layer_action->trigger();
    QKeyEvent released(QEvent::KeyRelease, Qt::Key_unknown, Qt::NoModifier);
    QApplication::sendEvent(camera_menu, &released);
    const auto& document = editor_.session.document();
    if (!check(document.layers_3d.all().size() == 1 && editor_.session.selection().primary,
               "menu activation creates and selects one 3D Layer")) return false;
    const auto layer = *editor_.session.selection().primary;
    const auto* group = document.find_group(layer);
    check(document.layers_3d.find(layer) && group && group->blend_mode == vecto::core::BlendMode::normal &&
          document.name_of(layer) == "3D Layer" && editor_.session.selection().ordered == std::vector{layer},
          "new layer has mandatory settings, Normal blend, name and exclusive selection");
    if (modifier == Qt::ShiftModifier)
      check(document.parent_of(layer) == source && !document.parent_of(source), "Shift creates a child layer");
    else if (modifier == Qt::ControlModifier)
      check(!document.parent_of(layer) && !document.parent_of(source), "Ctrl creates a sibling layer");
    else
      check(document.parent_of(source) == layer && !document.parent_of(layer), "default and Alt wrap selection");
    const auto created_document = document;
    const auto created_selection = editor_.session.selection();
    check(editor_.session.undo_size() == source_history + 1 && editor_.session.undo().ok &&
          editor_.session.document() == source_document && editor_.session.selection() == source_selection,
          "one undo restores hierarchy and selection");
    check(editor_.session.redo().ok && editor_.session.document() == created_document &&
          editor_.session.selection() == created_selection, "redo restores layer settings and selection");
  }
  if (!check(editor_.session.new_document().ok, "empty layer creation fixture")) return false;
  layer_action->trigger();
  check(editor_.session.document().layers_3d.all().size() == 1 && editor_.session.selection().primary &&
        !editor_.session.document().parent_of(*editor_.session.selection().primary) &&
        editor_.session.document().children_of(*editor_.session.selection().primary)->empty(),
        "unmodified creation without selection creates an empty root layer");
  if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.properties.set_properties({{std::string(vecto::core::kTransformPositionX), 140.0},
                              {std::string(vecto::core::kTransformPositionY), 90.0},
                              {std::string(vecto::core::kTransformRotation), 35.0},
                              {std::string(vecto::core::kTransformScaleX), -2.0},
                              {std::string(vecto::core::kTransformScaleY), 0.5},
                              {std::string(vecto::core::kTransformOriginX), 12.0},
                              {std::string(vecto::core::kTransformOriginY), -8.0},
                              {"transform.position.z", 60.0},
                              {"transform.rotation.x", 15.0},
                              {"transform.rotation.y", -25.0},
                              {"transform.scale.z", 1.5},
                              {"transform.origin.z", 5.0}}).ok,
      "preview fixture")) return false;
  const auto id = *editor_.session.selection().primary;
  sync_panels();
  const auto before = editor_.session.document();
  const auto history = editor_.session.undo_size();
  QMenu menu(canvas_);
  canvas_->populate_selection_context_menu(menu);
  auto* transform = menu.findChild<QMenu*>(QStringLiteral("CanvasTransformMenu"));
  auto* align = menu.findChild<QMenu*>(QStringLiteral("CanvasAlignMenu"));
  auto* reset = menu.findChild<QAction*>(QStringLiteral("CanvasResetCoordinates"));
  if (!check(transform && align && reset, "production canvas commands")) return false;
  QAction* rotate = nullptr;
  for (auto* action : transform->actions())
    if (action->text() == QStringLiteral("Rotate Clockwise 90 Degrees")) rotate = action;
  if (!check(rotate != nullptr, "rotation command")) return false;
  menu.popup(canvas_->mapToGlobal(QPoint(40, 40)));
  // Hover previews apply once the menus have handled the input event.
  rotate->hover();
  QApplication::processEvents();
  check(editor_.session.transaction_active() && editor_.session.document() != before &&
        editor_.session.undo_size() == history, "rotation hover previews without history");
  const auto rotated = editor_.session.document();
  rotate->hover();
  QApplication::processEvents();
  check(editor_.session.document() == rotated, "repeat hover does not accumulate rotation");
  reset->hover();
  QApplication::processEvents();
  const vecto::core::TransformIntent expected_transform;
  check(editor_.session.document().find_primitive(id)->transform == expected_transform &&
        editor_.session.undo_size() == history,
        "Reset Coordinates previews defaults for every transform channel");
  const auto expected = editor_.session.document();

  // Disabled submenu rows and separators must also end the previous preview.
  auto* disabled = align->actions().front();
  check(disabled->menu() && !disabled->isEnabled(), "selection alignment disabled for one root");
  align->popup(menu.mapToGlobal(QPoint(menu.width(), 0)));
  const QPoint point = align->actionGeometry(disabled).center();
  QMouseEvent move(QEvent::MouseMove, point, align->mapToGlobal(point),
                   Qt::NoButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(align, &move);
  QApplication::processEvents();
  check(!editor_.session.transaction_active() && editor_.session.document() == before &&
        editor_.session.undo_size() == history, "leaving an action restores intent without history");
  align->close();

  reset->hover();
  QApplication::processEvents();
  QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
  QApplication::sendEvent(&menu, &escape);
  QApplication::processEvents();
  check(!editor_.session.transaction_active() && editor_.session.document() == before &&
        editor_.session.undo_size() == history, "Escape cancels the preview");

  menu.popup(canvas_->mapToGlobal(QPoint(40, 40)));
  align->popup(menu.mapToGlobal(QPoint(menu.width(), 0)));
  reset->hover();
  QApplication::processEvents();
  const QPoint click = align->actionGeometry(reset).center();
  for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
    QMouseEvent event(type, click, align->mapToGlobal(click), Qt::LeftButton,
        type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(align, &event);
  }
  QApplication::processEvents();
  check(!editor_.session.transaction_active() && editor_.session.document() == expected &&
        editor_.session.undo_size() == history + 1, "click commits the hovered result exactly once");
  check(editor_.session.undo().ok && editor_.session.document() == before, "one undo restores pre-hover intent");
  align->close();
  menu.close();
  if (!check(editor_.session.new_document().ok, "background preference fixture")) return false;
  sync_panels();
  bool selected_background = false;
  QTimer::singleShot(0, this, [&] {
    auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    if (!popup) return;
    if (auto* swatch = popup->findChild<QAbstractButton*>(QStringLiteral("TransparencySwatchBlack"))) {
      swatch->click();
      selected_background = true;
    }
    if (popup->isVisible()) popup->close();
  });
  const auto background_point = canvas_->view_point_for_world({20, 20});
  for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
    QMouseEvent event(type, background_point, canvas_->mapToGlobal(background_point.toPoint()), Qt::RightButton,
        type == QEvent::MouseButtonPress ? Qt::RightButton : Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas_, &event);
  }
  QApplication::processEvents();
  check(selected_background && canvas_->transparency_background() == vecto::core::TransparencyBackground::black &&
        editor_.session.dirty(), "background menu updates the canvas and document save state");
  QSettings preferences;
  preferences.sync();
  check(preferences.value(QStringLiteral("view/transparencyBackground")).toString() == QStringLiteral("black"),
        "background menu persists the application preference");
  vecto::core::Editor restarted_editor;
  vecto::ui::windows::ProductCanvas restarted_canvas(restarted_editor, [] {}, [](QString) {}, [](QString) {}, [] {});
  check(restarted_canvas.transparency_background() == vecto::core::TransparencyBackground::black &&
        !restarted_editor.session.dirty(), "fresh canvas restores the last choice without dirtying the document");
  return passed;
}

}  // namespace vecto_desktop
