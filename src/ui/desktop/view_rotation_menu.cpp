#include "view_rotation_menu.hpp"

#include "../windows/attribute_tooltips.hpp"
#include "../windows/product_canvas.hpp"

#include <QtGui/QAction>
#include <QtGui/QKeySequence>
#include <QtWidgets/QMenu>

namespace vecto_desktop {
namespace {

constexpr double kRotateStepDegrees = 15.0;

QAction* add_view_action(QMenu& view, const QString& title, const QString& id,
                         Qt::Key shortcut) {
  auto* action = view.addAction(title);
  action->setObjectName(id);
  action->setShortcut(QKeySequence(shortcut));
  action->setToolTip(vecto::ui::windows::attribute_tooltip(id));
  action->setEnabled(vecto::ui::windows::ProductCanvas::view_rotation_supported());
  return action;
}

}  // namespace

void add_view_rotation_actions(QMenu& view, vecto::ui::windows::ProductCanvas& canvas,
                               std::function<bool()> typing) {
  view.setToolTipsVisible(true);
  auto* left = add_view_action(view, QStringLiteral("Rotate View Left 15°"),
                               QStringLiteral("RotateViewLeft"), Qt::Key_4);
  QObject::connect(left, &QAction::triggered, &view, [&canvas, typing] {
    if (!typing()) canvas.rotate_view_by(-kRotateStepDegrees);
  });
  auto* right = add_view_action(view, QStringLiteral("Rotate View Right 15°"),
                                QStringLiteral("RotateViewRight"), Qt::Key_6);
  QObject::connect(right, &QAction::triggered, &view, [&canvas, typing] {
    if (!typing()) canvas.rotate_view_by(kRotateStepDegrees);
  });
  auto* reset = add_view_action(view, QStringLiteral("Reset View Rotation"),
                                QStringLiteral("ResetViewRotation"), Qt::Key_5);
  QObject::connect(reset, &QAction::triggered, &view, [&canvas, typing] {
    if (!typing()) canvas.reset_view_rotation();
  });
  auto* flip = add_view_action(view, QStringLiteral("Flip View Horizontally"),
                               QStringLiteral("FlipViewHorizontal"), Qt::Key_H);
  flip->setCheckable(true);
  // The view, not the action, owns the state: project switches restore their own.
  QObject::connect(flip, &QAction::triggered, &view, [&canvas, flip, typing] {
    if (!typing()) canvas.toggle_view_flip();
    flip->setChecked(canvas.view_rotation().flip);
  });
  QObject::connect(&view, &QMenu::aboutToShow, flip,
                   [&canvas, flip] { flip->setChecked(canvas.view_rotation().flip); });
}

}  // namespace vecto_desktop
