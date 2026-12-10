#pragma once

#include "timeline_label_colors.hpp"
#include "vecto/core/document_primitives.hpp"
#include <QtGui/QPainter>


namespace vecto::ui::windows {
struct TimelineRangeColors {
  QColor fill, border, active_fill, active_border, arrow{QStringLiteral("#d0ccc6")};
};

// Shared preview/visibility strip geometry: rounded body, opposing arrow caps,
// body hover and an independent highlighted edge. Clipped ends have no cap.
void paint_timeline_range(QPainter& p, QRectF range, bool left, bool right,
                                 int active, const TimelineRangeColors& colors,
                                 Qt::PenStyle border_style = Qt::SolidLine);
}  // namespace vecto::ui::windows
