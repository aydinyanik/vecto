#include "timeline_playhead_widgets.hpp"
#include "../system_cursor.hpp"
#include "ui_theme_colors.hpp"
#include <QtWidgets/QWidget>
#include <cmath>

namespace vecto::ui::windows {

void paint_timeline_playhead_line(QPainter& painter, QPointF top, QPointF bottom,
                                         bool bounded_raster) {
  QColor color(QStringLiteral("#F47A20")); color.setAlphaF(0.5);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(color, 1.0));
  const auto device = painter.deviceTransform();
  if (!bounded_raster || painter.paintEngine()->type() != QPaintEngine::Raster ||
      top.x() != bottom.x() || device.type() > QTransform::TxScale ||
      device.m11() <= 0 || device.m22() <= 0) {
    painter.drawLine(top, bottom);
    return;
  }
  // Qt 6.8's raster fill parallelizes by span count, even for a very thin line.
  // Bound each draw to 16 physical rows so its few spans stay on the UI thread.
  // Clip the original stroke rather than splitting it: caps and fractional-DPR
  // coverage remain identical, and disjoint device-pixel bands never overblend.
  const auto bounds = device.mapRect(QRectF(top, bottom).normalized()
      .adjusted(-1, -1, 1, 1)).toAlignedRect();
  const auto logical = device.inverted();
  constexpr int band_height = 16;
  for (int y = bounds.top(); y < bounds.y() + bounds.height(); y += band_height) {
    const QRect band(bounds.x(), y, bounds.width(),
                     std::min(band_height, bounds.y() + bounds.height() - y));
    painter.save();
    painter.setClipRect(logical.mapRect(QRectF(band)), Qt::IntersectClip);
    painter.drawLine(top, bottom);
    painter.restore();
  }
}

void paint_timeline_playhead_label(QPainter& painter, QRectF rect, std::int32_t frame) {
  MotionPathUiStageScope stage("timeline.playhead_label_background");
  const QColor border(QStringLiteral("#F47A20"));
  const QColor fill(QStringLiteral("#8c4f22"));
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(border, 1.0)); painter.setBrush(fill);
  const auto* widget = dynamic_cast<const QWidget*>(painter.device());
  const qreal radius = ui_corner_radius(6.0, widget);
  painter.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
  stage.next("timeline.playhead_label_text");
  painter.setPen(QColor(QStringLiteral("#FFF4EA")));
  painter.drawText(rect, Qt::AlignCenter, QString::number(frame));
}

TimelinePlayheadOverlay::TimelinePlayheadOverlay(QTableView* table, std::function<double(int)> column_x)
  : QWidget(table), table_(table), column_x_(std::move(column_x)) {
  setAttribute(Qt::WA_TransparentForMouseEvents);
  setAttribute(Qt::WA_NoSystemBackground);
  setAttribute(Qt::WA_TranslucentBackground);
}

void TimelinePlayheadOverlay::setColumn(int column) {
  column_ = column;
  refreshLine();
}

std::optional<double> TimelinePlayheadOverlay::line_x() const {
  if (column_ < 0 || column_ >= table_->model()->columnCount()) return std::nullopt;
  const QRect viewport = table_->viewport()->geometry();
  const double x = viewport.left() + column_x_(column_);
  if (x < viewport.left() || x > viewport.right()) return std::nullopt;
  return x;
}

void TimelinePlayheadOverlay::refreshLine() {
  // This overlay is transparent and covers the whole key area: updating all of
  // it repaints every row and lane beneath on each played frame (about 8 ms at
  // 4K, enough to make 60 fps playback miss its ticks). Only the old and new
  // line strips change.
  const auto strip = [this](double x) { return QRect(int(std::floor(x)) - 2, 0, 5, height()); };
  const auto x = line_x();
  if (invalidated_x_ == x) return;
  if (invalidated_x_) update(strip(*invalidated_x_));
  if (x) update(strip(*x));
  invalidated_x_ = x;
}

void TimelinePlayheadOverlay::paintEvent(QPaintEvent*) {
  const auto x = line_x();
  if (!x) return;
  const QRect viewport = table_->viewport()->geometry();
  QPainter painter(this);
  paint_timeline_playhead_line(painter, QPointF(*x, 25.0), QPointF(*x, viewport.bottom()));
}

TimelinePlayheadHandle::TimelinePlayheadHandle(QWidget* parent)
  : QWidget(parent) {
  setObjectName(QStringLiteral("timelinePlayheadHandle"));
  setAttribute(Qt::WA_TranslucentBackground);
  setCursor(system_cursor(Qt::SizeHorCursor));
}

void TimelinePlayheadHandle::setFrame(std::int32_t frame) {
  frame_ = frame;
  setFixedWidth(std::max(30, fontMetrics().horizontalAdvance(QString::number(frame)) + 12));
  update();
}

void TimelinePlayheadHandle::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  paint_timeline_playhead_label(painter, rect(), frame_);
}

}  // namespace vecto::ui::windows
