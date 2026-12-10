#include "timeline_tween_marks.hpp"
#include "ui_theme_colors.hpp"

#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
constexpr double kInset = 5.0;   // handles stay clear of the cel's edges and resize grip
constexpr double kRail = 7.0;    // depth of the spacing rail along the cel's lower (Xsheet: right) side
constexpr double kHandle = 4.5;

// Pixel span of the cel along the time axis, and the rail's cross-axis position.
struct Span final {
  double first{}, last{}, rail{};
};
Span span_of(const core::DrawingSheetIntent& sheet, std::size_t index, const TweenAxis& axis, QRectF cell, bool vertical) {
  return {axis(sheet.exposures[index].start), axis(core::drawing_tween_end(sheet, index)),
          vertical ? cell.right() - kRail * 0.5 : cell.bottom() - kRail * 0.5};
}
QPointF at(double along, double across, bool vertical) { return vertical ? QPointF(across, along) : QPointF(along, across); }
double handle_position(const Span& span, double ease, bool ease_in) {
  const double usable = std::max(0.0, span.last - span.first - 2 * kInset);
  return ease_in ? span.last - kInset - ease * usable : span.first + kInset + ease * usable;
}
}  // namespace

void paint_tween_span(QPainter& painter, const core::DrawingSheetIntent& sheet, std::size_t index, QRectF cell,
                      const TweenAxis& axis, bool vertical, const core::Document* document) {
  const auto& exposure = sheet.exposures[index];
  if (!exposure.tween) return;
  const auto span = span_of(sheet, index, axis, cell, vertical);
  const bool live = core::drawing_tween_live(sheet, index);
  const auto end = core::drawing_tween_end(sheet, index);
  painter.save();
  painter.setClipRect(cell, Qt::IntersectClip);
  const auto accent = theme_color(QColor(QStringLiteral("#7cc8f2")));
  const auto broken = theme_color(QColor(QStringLiteral("#e0605a")));
  // Xsheet spans retain their tint; Dope Sheet gap rectangles stay transparent.
  if (vertical && live && end > exposure.end) {
    auto fill = accent;
    fill.setAlpha(46);
    const double from = axis(exposure.end);
    painter.fillRect(vertical ? QRectF(cell.left(), from, cell.width(), span.last - from)
                              : QRectF(from, cell.top(), span.last - from, cell.height()), fill);
  }
  // The rail: solid while the tween plays, dashed red when it holds (broken).
  QPen rail(live ? accent : broken, 1.2);
  if (!live) rail.setStyle(Qt::DashLine);
  painter.setPen(rail);
  painter.drawLine(at(span.first + 1, span.rail, vertical), at(span.last - 1, span.rail, vertical));
  // One tick per shown in-between, placed at its eased progress (a spacing chart).
  const auto tween = document ? core::resolved_drawing_tween(*document, *exposure.tween) : *exposure.tween;
  painter.setPen(QPen(live ? accent : broken, 1));
  for (auto frame = std::int64_t(exposure.start) + tween.step; frame < end; frame += tween.step) {
    const double progress = core::drawing_tween_progress(tween, exposure.start, end, double(frame));
    const double along = span.first + progress * (span.last - span.first);
    painter.drawLine(at(along, span.rail - kRail * 0.5, vertical), at(along, span.rail + kRail * 0.5, vertical));
  }
  // Ease Out (at A) and Ease In (at B) handles: small triangles on the rail.
  painter.setPen(Qt::NoPen);
  for (const bool ease_in : {false, true}) {
    const double along = handle_position(span, ease_in ? tween.ease_in : tween.ease_out, ease_in);
    QPainterPath handle;
    handle.moveTo(at(along, span.rail - kHandle, vertical));
    handle.lineTo(at(along + (ease_in ? -kHandle : kHandle), span.rail + kHandle * 0.6, vertical));
    handle.lineTo(at(along, span.rail + kHandle * 0.6, vertical));
    handle.closeSubpath();
    painter.fillPath(handle, live ? accent : broken);
  }
  if (!live) {  // a cross where key cel B is missing
    painter.setPen(QPen(broken, 1.5));
    const auto end = at(span.last - kInset, span.rail - kRail, vertical);
    painter.drawLine(end + QPointF(-3, -3), end + QPointF(3, 3));
    painter.drawLine(end + QPointF(-3, 3), end + QPointF(3, -3));
  }
  painter.restore();
}

std::optional<TweenHandle> tween_handle_at(const core::DrawingSheetIntent& sheet, std::size_t index, QRectF cell,
                                           const TweenAxis& axis, bool vertical, QPointF point, const core::Document* document) {
  const auto& exposure = sheet.exposures[index];
  if (!exposure.tween) return std::nullopt;
  const auto span = span_of(sheet, index, axis, cell, vertical);
  const double along = vertical ? point.y() : point.x(), across = vertical ? point.x() : point.y();
  if (std::abs(across - span.rail) > kRail) return std::nullopt;
  const auto tween = document ? core::resolved_drawing_tween(*document, *exposure.tween) : *exposure.tween;
  std::optional<TweenHandle> best;
  double nearest = kHandle + 2;
  for (const bool ease_in : {false, true}) {
    const double distance = std::abs(along - handle_position(span, ease_in ? tween.ease_in : tween.ease_out, ease_in));
    if (distance <= nearest) { nearest = distance; best = TweenHandle{exposure.start, ease_in}; }
  }
  return best;
}

double tween_handle_ease(const core::DrawingSheetIntent& sheet, std::size_t index, const TweenAxis& axis, bool ease_in,
                         bool vertical, QPointF point) {
  const double first = axis(sheet.exposures[index].start), last = axis(core::drawing_tween_end(sheet, index));
  const double usable = std::max(1.0, last - first - 2 * kInset);
  const double along = vertical ? point.y() : point.x();
  const double ease = ease_in ? (last - kInset - along) / usable : (along - first - kInset) / usable;
  return std::clamp(std::round(ease * 100) / 100, 0.0, 1.0);
}

}  // namespace vecto::ui::windows
