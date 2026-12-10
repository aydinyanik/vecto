#include "xsheet_header.hpp"
#include "drawing_cel_label.hpp"
#include "drawing_thumbnails.hpp"

#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <cmath>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
// Black or white, whichever reads on `band` laid over `under` at `alpha`.
QColor name_color(QColor band, QColor under, int alpha) {
  const auto mix = [&](int top, int bottom) { return (top * alpha + bottom * (255 - alpha)) / 255.0; };
  const double luminance = 0.2126 * mix(band.red(), under.red()) + 0.7152 * mix(band.green(), under.green()) +
                           0.0722 * mix(band.blue(), under.blue());
  return luminance > 0.45 * 255 ? QColor(Qt::black) : QColor(Qt::white);
}
}  // namespace

bool XsheetColumnDrag::follow(double x, const XsheetColumn* column, const core::Document& document) {
  if (!started && std::abs(x - press_x) < QApplication::startDragDistance()) return false;
  started = true;
  target = column && column->kind == XsheetKind::drawing && column->owner != layer &&
      document.parent_of(column->owner) == document.parent_of(layer) ? std::optional(column->owner) : std::nullopt;
  return true;
}

void paint_xsheet_header(QPainter& painter, const XsheetHeaderPaint& header, const core::Document& document,
                         DrawingThumbnails& thumbnails, qreal device_pixel_ratio) {
  constexpr int kBandAlpha = 150;
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  for (const auto& column : header.columns) {
    const QRectF title(header.left + column.x + 4, 0, column.width - 8, header.title);
    painter.setPen(header.text);
    if (column.kind == XsheetKind::drawing) {
      auto band = column.color;
      band.setAlpha(kBandAlpha);
      painter.fillRect(title.adjusted(-4, 0, 4, 0), band);
      painter.setPen(name_color(column.color, header.header, kBandAlpha));
    }
    const auto name = column.kind == XsheetKind::notes ? std::string_view{"Notes"}
        : document.name_of(column.kind == XsheetKind::dialogue ? column.source : column.owner);
    const QString prefix = column.kind == XsheetKind::dialogue ? QStringLiteral("♪ ") : column.kind == XsheetKind::camera ? QStringLiteral("Cam ") : QString{};
    painter.drawText(title, Qt::AlignVCenter | Qt::AlignLeft,
                     painter.fontMetrics().elidedText(prefix + QString::fromUtf8(name.data(), qsizetype(name.size())), Qt::ElideRight, int(title.width())));
    const auto* layer = column.kind == XsheetKind::drawing ? drawing_layer(document, column.owner) : nullptr;
    if (!layer || layer->children.empty()) continue;
    const QRectF slot(title.left(), header.title, title.width(), header.height - header.title - 4);
    const auto pixmap = thumbnails.thumbnail(layer->children.front(), DrawingThumbnails::bucket(slot.height() * device_pixel_ratio));
    if (pixmap.isNull()) continue;
    const auto size = pixmap.deviceIndependentSize().scaled(slot.size(), Qt::KeepAspectRatio);
    painter.drawPixmap(QRectF(slot.center() - QPointF(size.width(), size.height()) / 2, size), pixmap, pixmap.rect());
  }
  if (!header.drop) return;
  const auto& [layer, target] = *header.drop;
  const auto& columns = header.columns;
  const auto from = std::ranges::find(columns, layer, &XsheetColumn::owner);
  const auto to = std::ranges::find(columns, target, &XsheetColumn::owner);
  if (to == columns.end()) return;
  // Moving right lands after the target's whole subtree: its dialogue and nested layers.
  const auto inside = [&](core::Uuid id) {
    for (auto owner = std::optional(id); owner; owner = document.parent_of(*owner)) if (*owner == target) return true;
    return false;
  };
  auto last = to;
  while (last + 1 != columns.end() && (last + 1)->kind != XsheetKind::camera && inside((last + 1)->owner)) ++last;
  const bool right = from != columns.end() && from->x < to->x;
  const double x = header.left + (right ? last->x + last->width : to->x);
  painter.setPen(QPen(header.text, 3));
  painter.drawLine(QPointF(x, 0), QPointF(x, header.height));
}

}  // namespace vecto::ui::windows
