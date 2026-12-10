#include "hierarchy_mask_chips.hpp"

#include "hierarchy_tree_style.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"

#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPixmapCache>

namespace vecto::ui::windows {
namespace {

constexpr int chip_size() { return hierarchy_px(20); }
constexpr int chip_gap() { return hierarchy_px(4); }
constexpr int chip_margin() { return hierarchy_px(12); }

// The source's grayscale coverage, as the Mask reads it. Coverage is authored data and
// stays black and white in every interface theme.
QPixmap coverage(const QPixmap& thumbnail, QSize size, qreal dpr, bool luminance, bool invert) {
  if (thumbnail.isNull()) return {};
  const QString key = QStringLiteral("vecto-mask-chip-%1-%2x%3-%4-%5%6").arg(thumbnail.cacheKey())
      .arg(size.width()).arg(size.height()).arg(dpr).arg(luminance).arg(invert);
  QPixmap cached;
  if (QPixmapCache::find(key, &cached)) return cached;
  const QSize device = (QSizeF(size) * dpr).toSize();
  const QImage source = thumbnail.toImage().scaled(device, Qt::KeepAspectRatio, Qt::SmoothTransformation)
      .convertToFormat(QImage::Format_ARGB32_Premultiplied);
  QImage result(device, QImage::Format_ARGB32_Premultiplied);
  result.fill(Qt::black);
  const QPoint at((device.width() - source.width()) / 2, (device.height() - source.height()) / 2);
  QPainter painter(&result);
  if (luminance) {
    painter.drawImage(at, source.convertToFormat(QImage::Format_Grayscale8));
  } else {
    QImage white(source.size(), QImage::Format_ARGB32_Premultiplied);
    white.fill(Qt::white);
    QPainter alpha(&white);
    alpha.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    alpha.drawImage(0, 0, source);
    alpha.end();
    painter.drawImage(at, white);
  }
  painter.end();
  if (invert) result.invertPixels();
  cached = QPixmap::fromImage(std::move(result));
  cached.setDevicePixelRatio(dpr);
  QPixmapCache::insert(key, cached);
  return cached;
}

}  // namespace

std::vector<QRect> hierarchy_mask_chip_rects(const QRect& row, qsizetype count) {
  std::vector<QRect> rects;
  int x = row.right() - chip_margin() - int(count) * chip_size() - std::max<int>(0, int(count) - 1) * chip_gap();
  for (qsizetype i = 0; i < count; ++i) {
    rects.emplace_back(x, row.center().y() - chip_size() / 2, chip_size(), chip_size());
    x += chip_size() + chip_gap();
  }
  return rects;
}

int hierarchy_mask_chips_width(qsizetype count) {
  return count ? chip_margin() + int(count) * chip_size() + int(count - 1) * chip_gap() + hierarchy_px(8) : 0;
}

void paint_hierarchy_mask_chips(QPainter& painter, const QRect& row, const QVariantList& chips, bool selected,
                                const std::function<QPixmap(const QString& source)>& source) {
  const auto rects = hierarchy_mask_chip_rects(row, chips.size());
  const qreal dpr = painter.device() ? painter.device()->devicePixelRatioF() : 1.0;
  const qreal radius = ui_corner_radius(hierarchy_px(3));
  for (qsizetype i = 0; i < chips.size(); ++i) {
    const auto chip = chips[i].toMap();
    const QRect rect = rects[std::size_t(i)];
    const bool enabled = chip.value(QStringLiteral("enabled")).toBool();
    painter.save();
    painter.setOpacity(enabled ? 1.0 : 0.4);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(Qt::black));
    painter.drawRoundedRect(rect, radius, radius);
    const auto id = chip.value(QStringLiteral("source")).toString();
    const auto pixmap = id.isEmpty() || !source ? QPixmap{} : coverage(source(id), rect.size(), dpr,
        chip.value(QStringLiteral("luminance")).toBool(), chip.value(QStringLiteral("invert")).toBool());
    if (!pixmap.isNull()) {
      painter.save();
      QPainterPath clip;
      clip.addRoundedRect(rect, radius, radius);
      painter.setClipPath(clip);
      painter.drawPixmap(rect, pixmap);
      painter.restore();
    }
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(theme_color(QColor(selected ? "#E39B53" : "#6A6E68")), 1));
    painter.drawRoundedRect(rect.adjusted(0, 0, -1, -1), radius, radius);
    // Operation glyph in the lower-right corner, link badge in the upper-right.
    const QRect glyph(rect.right() - hierarchy_px(10), rect.bottom() - hierarchy_px(10), hierarchy_px(11), hierarchy_px(11));
    painter.setPen(Qt::NoPen);
    painter.setBrush(theme_color(QColor("#30332F")));
    painter.drawEllipse(glyph);
    QFont font = painter.font();
    font.setPixelSize(hierarchy_px(10));
    painter.setFont(font);
    painter.setPen(theme_color(QColor("#E6E2DA")));
    painter.drawText(glyph, Qt::AlignCenter, chip.value(QStringLiteral("glyph")).toString());
    if (chip.value(QStringLiteral("linked")).toBool()) {
      const QRect badge(rect.right() - hierarchy_px(9), rect.top() - hierarchy_px(1), hierarchy_px(10), hierarchy_px(10));
      painter.drawPixmap(badge, ui_icon_pixmap(u"link", badge.size(), theme_color(QColor("#5DDBEC")).name().toLatin1(), dpr));
    }
    painter.restore();
  }
}

std::optional<QString> hierarchy_mask_chip_at(const QRect& row, const QVariantList& chips, const QPoint& point) {
  const auto rects = hierarchy_mask_chip_rects(row, chips.size());
  for (qsizetype i = 0; i < chips.size(); ++i)
    if (rects[std::size_t(i)].contains(point)) return chips[i].toMap().value(QStringLiteral("id")).toString();
  return std::nullopt;
}

}  // namespace vecto::ui::windows
