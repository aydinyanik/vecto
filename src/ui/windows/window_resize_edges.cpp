#include "window_resize_edges.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

WindowResizeEdges::WindowResizeEdges(QWidget* shell)
  : shell_(shell) {
  const std::array<Qt::CursorShape, 8> cursors{
      Qt::SizeHorCursor, Qt::SizeHorCursor, Qt::SizeVerCursor, Qt::SizeVerCursor,
      Qt::SizeFDiagCursor, Qt::SizeBDiagCursor, Qt::SizeBDiagCursor, Qt::SizeFDiagCursor};
  for (std::size_t i = 0; i < handles_.size(); ++i) {
    handles_[i] = new QWidget(shell);
    handles_[i]->setObjectName(QStringLiteral("windowResizeEdge"));
    handles_[i]->setAttribute(Qt::WA_NoSystemBackground);
    handles_[i]->setCursor(system_cursor(cursors[i]));
    handles_[i]->setFocusPolicy(Qt::NoFocus);
  }
}

void WindowResizeEdges::update() {
  const int w = shell_->width(), h = shell_->height();
  constexpr int edge = 5, corner = 12;
  const std::array<QRect, 8> bounds{
      QRect(0, corner, edge, h - 2 * corner),
      QRect(w - edge, corner, edge, h - 2 * corner),
      QRect(corner, 0, w - 2 * corner, edge),
      QRect(corner, h - edge, w - 2 * corner, edge),
      QRect(0, 0, corner, corner), QRect(w - corner, 0, corner, corner),
      QRect(0, h - corner, corner, corner), QRect(w - corner, h - corner, corner, corner)};
  for (std::size_t i = 0; i < handles_.size(); ++i) {
    handles_[i]->setGeometry(bounds[i]);
    handles_[i]->setVisible(shell_->isWindow() && !shell_->isMaximized() && !shell_->isFullScreen());
    handles_[i]->raise();
  }
}

Qt::Edges WindowResizeEdges::edges_for(const QObject* widget) const {
  const std::array<Qt::Edges, 8> edges{
      Qt::LeftEdge, Qt::RightEdge, Qt::TopEdge, Qt::BottomEdge,
      Qt::LeftEdge | Qt::TopEdge, Qt::RightEdge | Qt::TopEdge,
      Qt::LeftEdge | Qt::BottomEdge, Qt::RightEdge | Qt::BottomEdge};
  for (std::size_t i = 0; i < handles_.size(); ++i)
    if (widget == handles_[i]) return edges[i];
  return {};
}

Qt::CursorShape WindowResizeEdges::cursor_for(Qt::Edges edges) {
  const bool horizontal = edges.testFlag(Qt::LeftEdge) || edges.testFlag(Qt::RightEdge);
  const bool vertical = edges.testFlag(Qt::TopEdge) || edges.testFlag(Qt::BottomEdge);
  if (horizontal && vertical)
    return edges.testFlag(Qt::LeftEdge) == edges.testFlag(Qt::TopEdge)
               ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
  return horizontal ? Qt::SizeHorCursor : Qt::SizeVerCursor;
}

}  // namespace vecto::ui::windows
