#include "reference_preview_data.hpp"
#include <QtGui/QPolygonF>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace vecto::ui::windows {
void paint_sound_waveform(QPainter& painter, QRectF area, std::span<const core::SoundWaveformBucket> buckets, QColor color) {
  painter.save(); painter.setClipRect(area); painter.setPen(QColor("#353941"));
  painter.drawLine(area.topLeft() + QPointF(0, area.height() / 2), area.topRight() + QPointF(0, area.height() / 2));
  if (!buckets.empty()) {
    painter.setPen(color);
    const int columns = std::max(1, int(area.width()));
    for (int x = 0; x < columns; ++x) {
      float minimum = 0, maximum = 0;
      const auto first = std::size_t(x) * buckets.size() / columns;
      const auto last = std::max(first + 1, std::size_t(x + 1) * buckets.size() / columns);
      for (auto i = first; i < last; ++i) { minimum = std::min(minimum, buckets[i].minimum); maximum = std::max(maximum, buckets[i].maximum); }
      painter.drawLine(QPointF(area.left() + x, area.center().y() - std::clamp(maximum, -1.f, 1.f) * area.height() / 2),
                       QPointF(area.left() + x, area.center().y() - std::clamp(minimum, -1.f, 1.f) * area.height() / 2));
    }
  }
  painter.restore();
}
void paint_reference_scene(QPainter& painter, QRectF area, const alembic::PreviewScene& scene, double yaw, double pitch, double zoom, QPointF pan) {
  painter.save(); painter.setClipRect(area); painter.setRenderHint(QPainter::Antialiasing);
  using Point = alembic::PreviewScene::Point;
  Point center{}, extent{};
  for (unsigned i = 0; i < 3; ++i) { center[i] = (scene.minimum[i] + scene.maximum[i]) / 2; extent[i] = scene.maximum[i] - scene.minimum[i]; }
  const double diameter = std::max(1e-6, std::hypot(extent[0], extent[1], extent[2]));
  const double scale = std::min(area.width(), area.height()) * .82 * zoom / diameter;
  const auto origin = area.center() + pan;
  std::vector<Point> view; view.reserve(scene.points.size());
  std::vector<QPointF> projected; projected.reserve(scene.points.size());
  for (const auto& p : scene.points) {
    const double x = p[0] - center[0], y = p[1] - center[1], z = p[2] - center[2];
    const double rx = std::cos(yaw) * x + std::sin(yaw) * z, rz = -std::sin(yaw) * x + std::cos(yaw) * z;
    const double ry = std::cos(pitch) * y - std::sin(pitch) * rz, depth = std::sin(pitch) * y + std::cos(pitch) * rz;
    view.push_back({rx, ry, depth}); projected.emplace_back(origin + QPointF(rx * scale, -ry * scale));
  }
  std::vector<std::size_t> order(scene.triangles.size()); std::iota(order.begin(), order.end(), 0);
  const auto depth = [&](std::size_t i) { const auto& t = scene.triangles[i]; return view[t[0]][2] + view[t[1]][2] + view[t[2]][2]; };
  std::sort(order.begin(), order.end(), [&](auto a, auto b) { return depth(a) < depth(b); });
  painter.setPen(Qt::NoPen);
  for (const auto i : order) {
    const auto& t = scene.triangles[i]; const auto& a = view[t[0]]; const auto& b = view[t[1]]; const auto& c = view[t[2]];
    const Point u{b[0]-a[0], b[1]-a[1], b[2]-a[2]}, v{c[0]-a[0], c[1]-a[1], c[2]-a[2]};
    const Point n{u[1]*v[2]-u[2]*v[1], u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0]};
    const double length = std::hypot(n[0], n[1], n[2]);
    const double light = length > 0 ? .35 + .55 * std::abs((n[0]*.3 + n[1]*.5 + n[2]*.8) / length) : .5;
    painter.setBrush(QColor::fromRgbF(.48 * light, .66 * light, .84 * light));
    painter.drawPolygon(QPolygonF{projected[t[0]], projected[t[1]], projected[t[2]]});
  }
  painter.setBrush(Qt::NoBrush); painter.setPen(QPen(QColor(138, 183, 218, 125), .75));
  for (const auto& edge : scene.edges) painter.drawLine(projected[edge[0]], projected[edge[1]]);
  painter.setPen(QPen(QColor("#a4cee9"), 2));
  for (const auto i : scene.point_cloud) painter.drawPoint(projected[i]);
  // Small orientation triad stays a UI overlay, independent of source bounds.
  const QPointF axes = area.bottomLeft() + QPointF(17, -17);
  painter.setPen(QPen(QColor("#d47e82"), 1.5)); painter.drawLine(axes, axes + QPointF(std::cos(yaw), std::sin(pitch)*std::sin(yaw))*12);
  painter.setPen(QPen(QColor("#8eb582"), 1.5)); painter.drawLine(axes, axes + QPointF(0, -std::cos(pitch))*12);
  painter.setPen(QPen(QColor("#7ba3d3"), 1.5)); painter.drawLine(axes, axes + QPointF(std::sin(yaw), -std::sin(pitch)*std::cos(yaw))*12);
  painter.restore();
}
}
