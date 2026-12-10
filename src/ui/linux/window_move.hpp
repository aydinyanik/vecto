#pragma once
#include <QtCore/Qt>

class QPoint;
class QWidget;

namespace vecto::ui::linux_platform {
// The press position is in Qt logical screen pixels, including monitor origin.
bool start_window_move(QWidget& shell, const QPoint& logical_screen_position);
bool start_window_resize(QWidget& shell, const QPoint& logical_screen_position, Qt::Edges edges);
void cancel_window_move(QWidget& shell);
}  // namespace vecto::ui::linux_platform
