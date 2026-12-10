#include "curve_tangent_controls.hpp"
#include "ui_theme_colors.hpp"
#include <QtGui/QPainter>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
double length(core::Point p) { return std::hypot(p.x, p.y); }
core::Point scaled(core::Point p, double scale) { return {p.x * scale, p.y * scale}; }
core::Point bounded_vector(std::span<const core::SplineProfilePoint> points, std::size_t index,
                           bool incoming, core::Point vector, bool adjacent, double minimum, double maximum) {
  const auto& point = points[index];
  const double left = adjacent ? (incoming && index ? points[index - 1].position : point.position) : 0;
  const double right = adjacent ? (!incoming && index + 1 < points.size() ? points[index + 1].position : point.position) : 1;
  return {std::clamp(vector.x, left - point.position, right - point.position),
          std::clamp(vector.y, minimum - point.value, maximum - point.value)};
}
double bound_scale(std::span<const core::SplineProfilePoint> points, std::size_t index,
                   bool incoming, core::Point vector, bool adjacent, double minimum, double maximum) {
  const auto& point = points[index];
  const double left = adjacent ? (index ? points[index - 1].position : point.position) : 0;
  const double right = adjacent ? (index + 1 < points.size() ? points[index + 1].position : point.position) : 1;
  if (adjacent && ((incoming && vector.x > 0) || (!incoming && vector.x < 0))) return 0;
  double result = 1;
  if (vector.x < 0) result = std::min(result, (point.position - left) / -vector.x);
  if (vector.x > 0) result = std::min(result, (right - point.position) / vector.x);
  if (vector.y < 0) result = std::min(result, (point.value - minimum) / -vector.y);
  if (vector.y > 0) result = std::min(result, (maximum - point.value) / vector.y);
  return std::clamp(result, 0.0, 1.0);
}
}

QPointF constrained_tangent_vector(QPointF baseline, QPointF desired,
                                  QPointF zero_direction, Qt::KeyboardModifiers modifiers) {
  const double size = std::hypot(baseline.x(), baseline.y());
  QPointF direction = size < .001 ? zero_direction : baseline;
  const double norm = std::hypot(direction.x(), direction.y());
  direction = norm > 0 ? direction / norm : QPointF(1, 0);
  if (modifiers.testFlag(Qt::ControlModifier))
    desired = direction * std::max(0.0, QPointF::dotProduct(desired, direction));
  if (modifiers.testFlag(Qt::AltModifier)) {
    const double n = std::hypot(desired.x(), desired.y());
    desired = n > .001 ? desired * (size / n) : baseline;
  }
  return desired;
}

void paint_curve_tangent(QPainter& painter, QPointF anchor, QPointF handle, bool linked) {
  auto ink = neutral_theme_color(QColor("#B1BAC3"));
  auto line = ink; line.setAlpha(150);
  painter.setPen(QPen(line, 1, Qt::DashLine));
  painter.drawLine(anchor, handle);
  painter.setPen(QPen(ink, 1.4));
  painter.setBrush(Qt::NoBrush);
  if (linked) painter.drawEllipse(handle, 3.5, 3.5);
  else painter.drawRect(QRectF(handle - QPointF(3.5, 3.5), QSizeF(7, 7)));
}

void drag_profile_tangent(std::span<core::SplineProfilePoint> points, std::size_t index,
                         bool incoming, QPointF delta, QSizeF scale,
                         Qt::KeyboardModifiers modifiers, bool adjacent_bounds,
                         double minimum, double maximum, bool circular) {
  auto& point = points[index];
  auto& handle = incoming ? point.in_handle : point.out_handle;
  auto& opposite = incoming ? point.out_handle : point.in_handle;
  const auto baseline = handle;
  const QPointF screen(baseline.x * scale.width(), -baseline.y * scale.height());
  const auto vector = constrained_tangent_vector(screen, screen + delta,
      QPointF(incoming ? -1 : 1, 0), modifiers);
  core::Point next{vector.x() / scale.width(), -vector.y() / scale.height()};
  if (circular && (index == 0 || index + 1 == points.size())) next.y = 0;
  if (modifiers.testFlag(Qt::ShiftModifier)) point.tangents_linked = false;
  const bool constrained = modifiers.testFlag(Qt::ControlModifier) || modifiers.testFlag(Qt::AltModifier);
  // Ordinary drags pin each coordinate to its edge. Scaling the whole vector
  // would pull the other coordinate back, or collapse the handle at an endpoint.
  if (!constrained) next = bounded_vector(points, index, incoming, next, adjacent_bounds, minimum, maximum);
  const bool both = index > 0 && index + 1 < points.size();
  if (point.tangents_linked && both) {
    const double old_length = length(baseline), other_length = length(opposite);
    // Linked weighted tangents preserve their length ratio as they are pulled.
    const double ratio = old_length > 1e-12 ? other_length / old_length : 1;
    if (!constrained) {
      if (ratio > 1e-12)
        next = scaled(bounded_vector(points, index, !incoming, scaled(next, -ratio),
            adjacent_bounds, minimum, maximum), -1 / ratio);
      handle = next; opposite = scaled(next, -ratio);
      return;
    }
    const auto other = scaled(next, -ratio);
    const double limit = std::min(bound_scale(points, index, incoming, next, adjacent_bounds, minimum, maximum),
                                 bound_scale(points, index, !incoming, other, adjacent_bounds, minimum, maximum));
    handle = scaled(next, limit); opposite = scaled(other, limit);
  } else {
    handle = constrained ? scaled(next, bound_scale(points, index, incoming, next, adjacent_bounds, minimum, maximum)) : next;
  }
}

void set_profile_tangent_mode(std::span<core::SplineProfilePoint> points, std::size_t index,
                             ProfileTangentCommand command, bool adjacent_bounds,
                             double minimum, double maximum) {
  auto& point = points[index];
  point.tangents_linked = command != ProfileTangentCommand::break_handles;
  if (!point.tangents_linked || index == 0 || index + 1 == points.size()) return;
  const double in_length = length(point.in_handle), out_length = length(point.out_handle);
  core::Point direction{point.out_handle.x - point.in_handle.x, point.out_handle.y - point.in_handle.y};
  const double norm = length(direction);
  direction = norm > 1e-12 ? scaled(direction, 1 / norm) : core::Point{1, 0};
  const bool symmetric = command == ProfileTangentCommand::symmetrize;
  auto in = scaled(direction, -(symmetric ? (in_length + out_length) * .5 : in_length));
  auto out = scaled(direction, symmetric ? (in_length + out_length) * .5 : out_length);
  const double limit = std::min(bound_scale(points, index, true, in, adjacent_bounds, minimum, maximum),
                               bound_scale(points, index, false, out, adjacent_bounds, minimum, maximum));
  point.in_handle = scaled(in, limit); point.out_handle = scaled(out, limit);
}

}  // namespace vecto::ui::windows
