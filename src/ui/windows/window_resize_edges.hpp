#pragma once

#include <QtCore/QRect>
#include <QtWidgets/QWidget>
#include <array>

namespace vecto::ui::windows {

// Transparent hit areas provide cursors without changing cursors owned by the
// canvas/tools or intercepting their mouse moves throughout the application.
class WindowResizeEdges {
 public:
  explicit WindowResizeEdges(QWidget* shell);

  void update();

  Qt::Edges edges_for(const QObject* widget) const;

  static Qt::CursorShape cursor_for(Qt::Edges edges);

 private:
  QWidget* shell_{};
  std::array<QWidget*, 8> handles_{};
};

}  // namespace vecto::ui::windows
