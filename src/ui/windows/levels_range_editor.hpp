#pragma once
#include "histogram_view.hpp"
#include "../numeric_field.hpp"
#include <QHideEvent>
#include <QPointer>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>

namespace vecto::ui::windows {
// A direct-manipulation surface for an existing authored numeric control. The
// numeric control remains the edit/transaction boundary, including animation.
class LevelsHandle final : public QWidget {
 public:
  LevelsHandle(ui::ScrubbableDoubleSpinBox* field, QColor color, QWidget* parent);
  std::function<void(double)> moveBy;
  std::function<void()> begin;
  void cancelGesture();
 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void focusOutEvent(QFocusEvent* event) override;
  void focusInEvent(QFocusEvent* event) override;
  void hideEvent(QHideEvent* event) override;
 private:
  void finish(bool cancel);
  QPointer<ui::ScrubbableDoubleSpinBox> field_;
  QColor color_;
  double start_{};
  bool dragging_{};
};

class LevelsRangeEditor final : public QWidget {
 public:
  // Input order: black, midpoint gamma, white. Output order: black, white.
  LevelsRangeEditor(std::vector<ui::ScrubbableDoubleSpinBox*> fields, bool input, QWidget* parent);
  const std::vector<LevelsHandle*>& handles() const;
  QRectF plotRect() const;
  void setHistogram(HistogramPresentation view);
  void refresh();
  void cancelGesture();
 protected:
  void resizeEvent(QResizeEvent* event) override;
  void paintEvent(QPaintEvent*) override;
 private:
  double fraction(std::size_t i) const;
  void edit(std::size_t i, double position);
  std::vector<ui::ScrubbableDoubleSpinBox*> fields_;
  std::vector<LevelsHandle*> handles_;
  HistogramPresentation histogram_;
  bool input_{};
  double initial_{};
};
}  // namespace vecto::ui::windows
