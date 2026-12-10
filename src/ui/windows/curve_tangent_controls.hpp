#pragma once

#include "vecto/core/noise.hpp"
#include <QtCore/QPointF>
#include <QtCore/QSizeF>
#include <QtCore/Qt>
#include <span>

class QPainter;

namespace vecto::ui::windows {

enum class ProfileTangentCommand { break_handles, link_handles, symmetrize };

// Tangent gestures in screen space: Ctrl length only; Alt angle only.
QPointF constrained_tangent_vector(QPointF baseline, QPointF desired,
                                  QPointF zero_direction, Qt::KeyboardModifiers modifiers);
void paint_curve_tangent(QPainter& painter, QPointF anchor, QPointF handle, bool linked);
void drag_profile_tangent(std::span<core::SplineProfilePoint> points, std::size_t index,
                         bool incoming, QPointF delta, QSizeF scale,
                         Qt::KeyboardModifiers modifiers, bool adjacent_bounds,
                         double minimum, double maximum, bool circular);
void set_profile_tangent_mode(std::span<core::SplineProfilePoint> points, std::size_t index,
                             ProfileTangentCommand command, bool adjacent_bounds,
                             double minimum, double maximum);

}  // namespace vecto::ui::windows
