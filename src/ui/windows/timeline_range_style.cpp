#include "timeline_range_style.hpp"
#include "ui_theme_colors.hpp"

#include <QtWidgets/QWidget>
#include <cmath>

namespace vecto::ui::windows {
void paint_timeline_range(QPainter& p, QRectF range, bool left, bool right,
                                 int active, const TimelineRangeColors& colors,
                                 Qt::PenStyle border_style) {
  p.save(); p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(active == 0 ? colors.active_border : colors.border, 1, border_style));
  p.setBrush(active == 0 ? colors.active_fill : colors.fill);
  const auto* widget = dynamic_cast<const QWidget*>(p.device());
  const qreal corner = ui_corner_radius(3, widget);
  p.drawRoundedRect(range, corner, corner);
  if ((active == -1 && left) || (active == 1 && right)) {
    p.save();
    p.setClipRect(active < 0
        ? QRectF(range.left()-1, range.top()-1, 10, range.height()+2)
        : QRectF(range.right()-9, range.top()-1, 10, range.height()+2), Qt::IntersectClip);
    p.setBrush(Qt::NoBrush); p.setPen(QPen(colors.active_border, 1.5, border_style));
    p.drawRoundedRect(range, corner, corner); p.restore();
  }
  const double radius = std::min(4.0, range.height() / 4);
  const auto arrow = [&](bool end) {
    const QPointF point(end ? range.right()-8 : range.left()+8, range.center().y());
    const double side = end ? 1 : -1;
    QPolygonF shape;
    shape << point + QPointF(side*radius, 0)
          << point + QPointF(-side*radius/2, -radius)
          << point + QPointF(-side*radius/2, radius);
    p.setPen(Qt::NoPen);
    p.setBrush(active == (end ? 1 : -1) ? QColor("#ffffff") : colors.arrow);
    p.drawPolygon(shape);
  };
  if (range.width() >= 16) { if (left) arrow(false); if (right) arrow(true); }
  p.restore();
}

}  // namespace vecto::ui::windows
