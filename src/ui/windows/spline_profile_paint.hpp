#pragma once
#include "vecto/core/document.hpp"
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QWidget>
#include <functional>
#include <span>
#include <vector>

namespace vecto::ui::windows {
using ProfileMap = std::function<QPointF(double, double)>;
// Drops ids missing from points; an empty result selects the first point, as the live editor does.
std::vector<core::Uuid> effective_profile_selection(std::span<const core::SplineProfilePoint> points,
    std::vector<core::Uuid> selected);
QPainterPath spline_profile_path(std::span<const core::SplineProfilePoint> points, const ProfileMap& map);
void paint_profile_grid(QPainter& painter, QRectF graph, const QWidget& theme);
void paint_profile_tangents(QPainter& painter, std::span<const core::SplineProfilePoint> points,
    const ProfileMap& map, std::size_t selected);
void paint_profile_points(QPainter& painter, std::span<const core::SplineProfilePoint> points,
    const ProfileMap& map, QColor accent, const QWidget& theme,
    const std::function<bool(const core::Uuid&)>& selected = {});
}
