#pragma once

#include "vecto/application/workspace.hpp"
#include "resize_edge.hpp"
#include "latest_pointer_frame_coalescer.hpp"
#include "ui_theme_colors.hpp"

#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <functional>

namespace vecto::ui::windows {

class TimelineResizeHandle final : public ResizeEdge {
 public:
  static constexpr int strip_height = 8;
  TimelineResizeHandle(application::WorkspaceState& workspace,
      std::function<void()> changed, std::function<void()> committed, QWidget* parent);
  void setDisplayedHeight(int height) noexcept;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void hideEvent(QHideEvent* event) override;

 private:
  void apply_drag_sample(QPointF global);
  void cancel();
  application::WorkspaceState& workspace_;
  std::function<void()> changed_, committed_;
  int displayed_height_{260}, original_height_{}, drag_height_{};
  double press_y_{};
  bool dragging_{};
  LatestPointerFrameCoalescer pointer_updates_;
};

}  // namespace vecto::ui::windows
