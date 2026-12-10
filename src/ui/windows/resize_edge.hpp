#pragma once

#include <QtGui/QPainter>
#include <QtWidgets/QFrame>

namespace vecto::ui::windows {

// Generous hit target; only the full boundary line reacts to pointer hover.
class ResizeEdge : public QFrame {
 public:
  explicit ResizeEdge(Qt::Orientation orientation, QWidget* parent);
 protected:
  void enterEvent(QEnterEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void paintEvent(QPaintEvent*) override;
 private:
  Qt::Orientation orientation_;
  bool hovered_{};
};

}  // namespace vecto::ui::windows
