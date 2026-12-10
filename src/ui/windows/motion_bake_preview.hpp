#pragma once
#include "vecto/core/motion_bake.hpp"
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QWidget>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace vecto::ui::windows {
// Dialog-local comparison only. Neither source intent nor the scene evaluator is changed.
class MotionBakePreview final : public QWidget {
 public:
  explicit MotionBakePreview(QWidget* parent);
  void clear(QString message = QStringLiteral("Preparing curve preview…"));
  void compare(const core::MotionBakeResult& result, std::size_t index);
 protected:
  void resizeEvent(QResizeEvent*) override;
  void paintEvent(QPaintEvent*) override;
 private:
  void rebuild();
  QString empty_message_{QStringLiteral("Preparing curve preview…")};
  double first_{}, last_{1}, low_{}, high_{1};
  std::vector<QPointF> source_, baked_, keys_;
  QPainterPath source_path_, baked_path_, markers_;
};
}  // namespace vecto::ui::windows
