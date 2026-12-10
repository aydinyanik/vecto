#pragma once
#include <QtWidgets/QGraphicsProxyWidget>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QGraphicsView>

namespace vecto::ui::windows {
// The widget a key press reaches. A field embedded in a graphics scene (a Node Graph card's
// row) leaves the application focus on the scene's view; its keys go to the field the scene's
// focused proxy holds. Shortcut filters that let text fields keep their keys judge this widget.
inline QWidget* keyboard_focus_widget(QWidget* focus) {
  auto* view = qobject_cast<QGraphicsView*>(focus);
  auto* scene = view ? view->scene() : nullptr;
  auto* proxy = scene ? dynamic_cast<QGraphicsProxyWidget*>(scene->focusItem()) : nullptr;
  auto* embedded = proxy && proxy->widget() ? proxy->widget()->focusWidget() : nullptr;
  return embedded ? embedded : focus;
}
}  // namespace vecto::ui::windows
