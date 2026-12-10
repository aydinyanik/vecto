#pragma once

#include <QtCore/QRect>
#include <QtCore/QString>
#include <QtCore/QVariant>
#include <QtGui/QPixmap>

#include <functional>
#include <optional>
#include <vector>

class QPainter;

namespace vecto::ui::windows {

// The Mask chips of an FX, FX Group, Fill or Stroke row (kHierarchyMaskChipsRole):
// right-aligned in combination order, each the grayscale coverage of its source with
// an operation glyph, dimmed when disabled and badged when linked.

// The chips' rectangles in `row`, left to right.
[[nodiscard]] std::vector<QRect> hierarchy_mask_chip_rects(const QRect& row, qsizetype count);
// The width the chips take, including their margin; zero without chips.
[[nodiscard]] int hierarchy_mask_chips_width(qsizetype count);
// `source` returns the cached thumbnail of a source object (null while it loads).
void paint_hierarchy_mask_chips(QPainter& painter, const QRect& row, const QVariantList& chips, bool selected,
                                const std::function<QPixmap(const QString& source)>& source);
// The Mask id of the chip at `point`.
[[nodiscard]] std::optional<QString> hierarchy_mask_chip_at(const QRect& row, const QVariantList& chips,
                                                            const QPoint& point);

}  // namespace vecto::ui::windows
