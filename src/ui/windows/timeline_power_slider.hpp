#pragma once
#include "../numeric_field.hpp"
#include "timeline_range_style.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include <QtCore/QSignalBlocker>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <cmath>
#include <functional>

namespace vecto::ui::windows {
class TimelinePowerSlider final : public QWidget {
 public:
  using Command = std::function<void(const core::ActionResult&)>;
  struct ViewRange {
    std::function<core::TimelineIntent()> bounds, visible;
    std::function<void(int, int)> set;
  };
  TimelinePowerSlider(core::EditorServices& editor, Command command, QWidget* parent = nullptr);
  TimelinePowerSlider(core::EditorServices& editor, Command command, std::optional<ViewRange> view,
                      QWidget* parent = nullptr);
  void refresh();
  QRectF barRect() const;
  double frameX(double frame) const;
  QPointF handlePoint(bool end) const;
  void cancel();
 protected:
  bool eventFilter(QObject* watched, QEvent* e) override;
  void enterEvent(QEnterEvent* e) override;
  void leaveEvent(QEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent* e) override;
  void mouseMoveEvent(QMouseEvent* e) override;
  void mouseReleaseEvent(QMouseEvent* e) override;
  void mouseDoubleClickEvent(QMouseEvent* e) override;
  void keyPressEvent(QKeyEvent* e) override;
  void hideEvent(QHideEvent*) override;
  void contextMenuEvent(QContextMenuEvent* e) override;
 private:
  core::TimelineIntent full_range() const;
  core::TimelineIntent current_range() const;
  void apply_range(int start, int end);
  void update_hover(QPointF point);
  int hover_part_{2}; // -1/1 endpoints, 0 selected body, 2 outside.
  core::EditorServices& editor_; Command command_;
  std::optional<ViewRange> view_;
  ui::ScrubbableDoubleSpinBox* fields_[2]{};
  core::TimelineIntent baseline_; std::optional<core::TimelineIntent> previous_;
  bool refreshing_{}, dragging_{}, numeric_{}; int part_{}; double origin_{};
};
} // namespace vecto::ui::windows
