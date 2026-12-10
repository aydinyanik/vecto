#include "canvas_label_cache.hpp"

#include "../../renderer/skia_scene_draw.hpp"
#include "ui_theme.hpp"
#include "ui_theme_colors.hpp"

#include <QtGui/QFontMetricsF>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>

#include <cmath>
#include <cstring>
#include <vector>

namespace vecto::ui::windows {

std::shared_ptr<const renderer::OverlayLabelImage> CanvasLabelCache::image(const QString& text, double device_scale) {
  // The key folds in the corner rounding (0-200%) so a rounding change redraws the tags.
  const int theme = static_cast<int>(ui_theme()) * 1000 + ui_rounding_percent();
  if (theme != theme_ || device_scale != scale_) {
    images_.clear();
    theme_ = theme;
    scale_ = device_scale;
  }
  if (const auto found = images_.constFind(text); found != images_.cend()) return *found;
  if (images_.size() >= 128) images_.clear(); // Live measurements must not retain every sampled label.
  // The tooltip's look: a small rounded tag in the theme's tooltip colors.
  QFont font = QApplication::font();
  font.setPixelSize(11);
  font.setWeight(QFont::DemiBold);
  const QFontMetricsF metrics(font);
  const QSizeF size(std::ceil(metrics.horizontalAdvance(text)) + 10, std::ceil(metrics.height()) + 4);
  QImage image(int(std::ceil(size.width() * device_scale)), int(std::ceil(size.height() * device_scale)),
               QImage::Format_ARGB32_Premultiplied);
  image.setDevicePixelRatio(device_scale);
  image.fill(Qt::transparent);
  {
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(neutral_theme_color(QColor(0x44, 0x44, 0x44)), 1));
    painter.setBrush(neutral_theme_color(QColor(0x2A, 0x2A, 0x2A)));
    const qreal radius = ui_corner_radius(3);
    painter.drawRoundedRect(QRectF(QPointF(0.5, 0.5), size - QSizeF(1, 1)), radius, radius);
    painter.setFont(font);
    painter.setPen(neutral_theme_color(QColor(0xCC, 0xCC, 0xCC)));
    painter.drawText(QRectF(QPointF(), size), Qt::AlignCenter, text);
  }
  std::vector<std::uint8_t> bgra(std::size_t(image.width()) * std::size_t(image.height()) * 4);
  for (int y = 0; y < image.height(); ++y)
    std::memcpy(bgra.data() + std::size_t(y) * std::size_t(image.width()) * 4, image.constScanLine(y),
                std::size_t(image.width()) * 4);
  auto label = std::make_shared<const renderer::OverlayLabelImage>(image.width(), image.height(), std::move(bgra));
  images_.insert(text, label);
  return label;
}

}  // namespace vecto::ui::windows
