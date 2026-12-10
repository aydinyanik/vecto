#pragma once

#include <QtWidgets/QDockWidget>
#include <functional>

class QMouseEvent;
class QPainter;

namespace vecto::ui::windows {

// Shared dotted grip painting for toolbar and editor docking handles.
void paint_toolbar_grip(QPainter& painter, const QRect& bounds, Qt::Orientation axis);

// Native dock movement through a dedicated grip; frame input retains resizing.
class ToolbarDock final : public QDockWidget {
 public:
  ToolbarDock(QString title, QWidget* parent);
  void setGripAxis(Qt::Orientation axis);
  void sendGripEvent(QMouseEvent* event);
  void sendNativeGripEvent(QMouseEvent* event);
  std::function<bool(QMouseEvent*)> gripEventFilter;
};

}  // namespace vecto::ui::windows
