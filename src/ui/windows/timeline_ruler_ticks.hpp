#pragma once
#include "ui_theme_colors.hpp"
#include <QtGui/QPainter>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
int timeline_frame_interval(double fps);
double timeline_grid_step(double fps, double span, double pixels, double minimum_pixels = 24, bool subframes = false);
template<class FrameX>
void paint_timeline_ruler_numbers(QPainter& painter, double start, double span, double width,
    double fps, FrameX frame_x, double top = 3, bool subframes = false, double label_step = 0) {
  const double grid = timeline_grid_step(fps, span, width, 24, subframes);
  const double step = label_step > 0 ? label_step :
      grid * std::max(1.0, std::ceil(66 * span / (std::max(1.0, width) * grid)));
  painter.setPen(theme_color(QColor("#c8c5c1")));
  const double first = std::ceil(start / step) * step;
  const int decimals = subframes ? std::clamp(static_cast<int>(std::ceil(-std::log10(grid))), 0, 6) : 0;
  const int limit = static_cast<int>(std::clamp(width / 24 + 2, 1.0, 10000.0));
  for (int i = 0; i < limit; ++i) {
    const double frame = first + i * step;
    if (frame > start + span) break;
    const auto text = QString::number(std::abs(frame) < step * .25 ? 0.0 : frame, 'f', decimals);
    const double text_width = painter.fontMetrics().horizontalAdvance(text) + 4;
    const QRectF bounds(frame_x(frame) - text_width / 2, top, text_width, 24);
    painter.drawText(bounds, Qt::AlignCenter, text);
  }
}
} // namespace vecto::ui::windows
