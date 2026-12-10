#include "color_set_flash.hpp"

#include "ui_theme_colors.hpp"

#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <utility>

namespace vecto::ui::windows {

namespace {

constexpr int kChip = 18;
constexpr int kPadding = 4;
constexpr int kOffset = 18;  // Clear of the brush cursor.
constexpr int kVisibleMs = 700;

}  // namespace

ColorSetFlash::ColorSetFlash(QWidget* parent)
    : QWidget(parent, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput) {
  setObjectName(QStringLiteral("ColorSetFlash"));
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_TransparentForMouseEvents);
  setAttribute(Qt::WA_ShowWithoutActivating);
  hide_timer_.setSingleShot(true);
  hide_timer_.setInterval(kVisibleMs);
  connect(&hide_timer_, &QTimer::timeout, this, &QWidget::hide);
}

void ColorSetFlash::flash(std::vector<QColor> colors, std::optional<std::size_t> active, QColor loose, QPoint global) {
  colors_ = std::move(colors);
  active_ = active;
  loose_ = loose;
  const int count = active_ ? static_cast<int>(colors_.size()) : 1;
  setFixedSize(count * kChip + 2 * kPadding, kChip + 2 * kPadding);
  move(global + QPoint(kOffset, kOffset));
  update();
  show();
  raise();
  hide_timer_.start();
}

void ColorSetFlash::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  // Interface chrome around authored colors, like the hold-C cross.
  const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  painter.setPen(QPen(theme_color(QColor(0x51, 0x54, 0x4b)), 1.0));
  painter.setBrush(theme_color(QColor(0x20, 0x21, 0x1e)));
  painter.drawRoundedRect(frame, ui_corner_radius(6, this), ui_corner_radius(6, this));
  const QRect strip(kPadding, kPadding, width() - 2 * kPadding, kChip);
  QPainterPath shape;
  shape.addRoundedRect(QRectF(strip), ui_corner_radius(3, this), ui_corner_radius(3, this));
  painter.save();
  painter.setClipPath(shape);
  if (!active_) {
    painter.fillRect(strip, loose_);
  } else {
    for (std::size_t index = 0; index < colors_.size(); ++index)
      painter.fillRect(QRect(strip.left() + static_cast<int>(index) * kChip, strip.top(), kChip, kChip), colors_[index]);
  }
  painter.restore();
  const QRectF marked = active_ ? QRectF(strip.left() + static_cast<int>(*active_) * kChip, strip.top(), kChip, kChip)
                                : QRectF(strip);
  const QRectF ring = marked.adjusted(1.5, 1.5, -1.5, -1.5);
  const qreal ring_radius = ui_corner_radius(2, this);
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(QColor(0, 0, 0, 150), 3.0));
  painter.drawRoundedRect(ring, ring_radius, ring_radius);
  painter.setPen(QPen(theme_color(QColor(QStringLiteral("#D6924E"))), 2.0));
  painter.drawRoundedRect(ring, ring_radius, ring_radius);
}

}  // namespace vecto::ui::windows
