#pragma once

#include "motion_path_ui_event_trace.hpp"
#include <QtGui/QPaintEngine>
#include <QtGui/QPainter>
#include <QtWidgets/QTableView>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>

namespace vecto::ui::windows {

void paint_timeline_playhead_line(QPainter& painter, QPointF top, QPointF bottom,
                                         bool bounded_raster = false);

void paint_timeline_playhead_label(QPainter& painter, QRectF rect, std::int32_t frame);

class TimelinePlayheadOverlay final : public QWidget {
 public:
  TimelinePlayheadOverlay(QTableView* table, std::function<double(int)> column_x);

  void setColumn(int column);
  // Repaints only the strips of the previous and current line (after a scroll or zoom too).
  void refreshLine();

 protected:
  void paintEvent(QPaintEvent*) override;

 private:
  [[nodiscard]] std::optional<double> line_x() const;
  QTableView* table_{};
  std::function<double(int)> column_x_;
  int column_{-1};
  std::optional<double> invalidated_x_;
};

class TimelinePlayheadHandle final : public QWidget {
 public:
  explicit TimelinePlayheadHandle(QWidget* parent);

  void setFrame(std::int32_t frame);

 protected:
  void paintEvent(QPaintEvent*) override;

 private:
  std::int32_t frame_{};
};

}  // namespace vecto::ui::windows
