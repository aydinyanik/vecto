#pragma once

#include "ui_icons.hpp"

#include <QtGui/QFocusEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QCheckBox>

namespace vecto::ui::windows {

// Independent checkbox semantics with a centered, indicator-free segment face.
// Mouse focus never masks checked state; keyboard focus uses background only.
class SegmentedCheckBox final : public QCheckBox {
 public:
  enum class Edge { left, middle, right };

  SegmentedCheckBox(QString text, Edge edge, QWidget* parent = nullptr);

  void setIconName(QString name);

 protected:
  bool hitButton(const QPoint& point) const override;

  void paintEvent(QPaintEvent*) override;

  void focusInEvent(QFocusEvent* event) override;

  void focusOutEvent(QFocusEvent* event) override;

  void mousePressEvent(QMouseEvent* event) override;

 private:
  Edge edge_;
  QString icon_name_;
  bool keyboard_focus_{};
};

}  // namespace vecto::ui::windows
