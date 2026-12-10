#pragma once
// Shape tween spans on the Dope Sheet and Xsheet (docs/features/shape-tween.md section 7):
// a tick per in-between, spaced by the easing like a spacing chart, an Ease Out handle
// at key cel A and an Ease In handle at key cel B, and the broken-tween mark.
#include "vecto/core/drawing_sheet.hpp"

#include <QtCore/QRectF>

#include <functional>
#include <optional>

class QPainter;

namespace vecto::ui::windows {

// Timeline positions along the span's axis: frame -> pixel.
using TweenAxis = std::function<double(double frame)>;

// Paints exposure `index` of `sheet` (which holds a tween) along its span, which runs to
// key cel B across any gap; `cell` bounds the span's row (the Xsheet: column).
// `vertical`: the Xsheet's top-to-bottom frames, else the Dope Sheet's left-to-right.
void paint_tween_span(QPainter& painter, const core::DrawingSheetIntent& sheet, std::size_t index, QRectF cell,
                      const TweenAxis& axis, bool vertical, const core::Document* document = nullptr);

// An ease handle under `point`, with the span it edits.
struct TweenHandle final {
  std::int32_t start{};  // the tweened exposure
  bool ease_in{};        // false: Ease Out at A
};
[[nodiscard]] std::optional<TweenHandle> tween_handle_at(const core::DrawingSheetIntent& sheet, std::size_t index,
                                                         QRectF cell, const TweenAxis& axis, bool vertical, QPointF point, const core::Document* document = nullptr);
// The ease amount (0-1) a handle of exposure `index` dragged to `point` sets.
[[nodiscard]] double tween_handle_ease(const core::DrawingSheetIntent& sheet, std::size_t index, const TweenAxis& axis,
                                       bool ease_in, bool vertical, QPointF point);

}  // namespace vecto::ui::windows
