#pragma once

#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {

// Filled letter outlines from vecto-wordmark.svg, in its original SVG coordinates.
[[nodiscard]] const QPainterPath& vecto_wordmark_outline();

class VectoWordmark final : public QLabel {
 public:
  explicit VectoWordmark(QWidget* parent);

 protected:
  void paintEvent(QPaintEvent*) override;
};

}  // namespace vecto::ui::windows
