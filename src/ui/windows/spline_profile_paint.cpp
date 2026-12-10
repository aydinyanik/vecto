#include "spline_profile_paint.hpp"
#include "ui_theme.hpp"
#include "curve_tangent_controls.hpp"
#include <algorithm>

namespace vecto::ui::windows {
std::vector<core::Uuid> effective_profile_selection(std::span<const core::SplineProfilePoint> points,
    std::vector<core::Uuid> selected) {
  std::erase_if(selected, [&](const core::Uuid& id) {
    return std::ranges::find(points, id, &core::SplineProfilePoint::id) == points.end();
  });
  if (selected.empty() && !points.empty()) selected.push_back(points.front().id);
  return selected;
}
QPainterPath spline_profile_path(std::span<const core::SplineProfilePoint> points, const ProfileMap& map) {
  QPainterPath path;
  if (points.size() < 2) return path;
  path.moveTo(map(points.front().position, points.front().value));
  for (std::size_t index = 0; index + 1 < points.size(); ++index) {
    const auto& first = points[index]; const auto& second = points[index + 1];
    path.cubicTo(map(first.position + first.out_handle.x, first.value + first.out_handle.y),
        map(second.position + second.in_handle.x, second.value + second.in_handle.y),
        map(second.position, second.value));
  }
  return path;
}
void paint_profile_grid(QPainter& painter, QRectF graph, const QWidget& theme) {
  painter.setPen(QPen(theme_color(QColor("#484A46"), &theme), 1));
  painter.drawRect(graph);
  for (int division = 1; division < 4; ++division) {
    const double x = graph.left() + graph.width() * division / 4.0;
    const double y = graph.top() + graph.height() * division / 4.0;
    painter.drawLine(QPointF(x, graph.top()), QPointF(x, graph.bottom()));
    painter.drawLine(QPointF(graph.left(), y), QPointF(graph.right(), y));
  }
}
void paint_profile_tangents(QPainter& painter, std::span<const core::SplineProfilePoint> points,
    const ProfileMap& map, std::size_t selected) {
  if (selected >= points.size()) return;
  const auto& point = points[selected];
  const auto anchor = map(point.position, point.value);
  if (selected > 0) paint_curve_tangent(painter, anchor,
      map(point.position + point.in_handle.x, point.value + point.in_handle.y), point.tangents_linked);
  if (selected + 1 < points.size()) paint_curve_tangent(painter, anchor,
      map(point.position + point.out_handle.x, point.value + point.out_handle.y), point.tangents_linked);
}
void paint_profile_points(QPainter& painter, std::span<const core::SplineProfilePoint> points,
    const ProfileMap& map, QColor accent, const QWidget& theme,
    const std::function<bool(const core::Uuid&)>& selected) {
  for (const auto& point : points) {
    painter.setPen(QPen(accent, 2));
    painter.setBrush(selected && selected(point.id) ? accent : theme_color(QColor("#FFFDF9"), &theme));
    const auto p = map(point.position, point.value);
    painter.drawPolygon(QPolygonF{p + QPointF(0, -5), p + QPointF(5, 0), p + QPointF(0, 5), p + QPointF(-5, 0)});
  }
}
}
