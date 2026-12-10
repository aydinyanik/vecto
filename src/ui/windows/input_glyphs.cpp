#include "input_glyphs.hpp"
#include "ui_theme_colors.hpp"
#include <QtCore/QBuffer>
#include <QtGui/QFontMetrics>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QWidget>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
constexpr int kCapHeight = 15;
QColor text_color() { return neutral_theme_color(QColor(0xC7, 0xC1, 0xB8)); }
QColor strong_color() { return neutral_theme_color(QColor(0xD9, 0xDB, 0xD4)); }
QColor muted_color() { return neutral_theme_color(QColor(0x85, 0x89, 0x84)); }
QColor cap_fill() { return neutral_theme_color(QColor(0x2A, 0x2B, 0x28)); }
QColor cap_border() { return neutral_theme_color(QColor(0x4B, 0x4D, 0x49)); }
QColor accent() { return theme_color(QColor(0xD4, 0x86, 0x43)); }
QColor accent_text() { return neutral_theme_color(QColor(0x19, 0x1A, 0x18)); }
bool mouse_key(const QString& key) {
  return key == u"LMB" || key == u"MMB" || key == u"RMB" || key == u"Wheel";
}

Qt::KeyboardModifier modifier_of(const QString& key) {
  if (key == u"Shift") return Qt::ShiftModifier;
  if (key == u"Ctrl") return Qt::ControlModifier;
  if (key == u"Alt") return Qt::AltModifier;
  return Qt::NoModifier;
}

QString cap_label(const QString& key) {
#ifdef Q_OS_MACOS
  if (key == u"Ctrl") return QStringLiteral("⌘");
  if (key == u"Alt") return QStringLiteral("⌥");
#endif
  return key;
}

// A small mouse with the used button filled in.
void draw_mouse(QPainter& painter, const QString& key, QRectF box) {
  QPainterPath body;
  body.addRoundedRect(box, 4.5, 4.5);
  const double split = box.top() + box.height() * 0.42;
  QRectF button;
  if (key == u"LMB") button = QRectF(box.left(), box.top(), box.width() / 2, split - box.top());
  else if (key == u"RMB") button = QRectF(box.center().x(), box.top(), box.width() / 2, split - box.top());
  QPainterPath fill;
  if (!button.isNull()) {
    QPainterPath area;
    area.addRect(button);
    fill = body.intersected(area);
  } else {
    fill.addRoundedRect(QRectF(box.center().x() - 1.25, box.top() + 2, 2.5, split - box.top() - 1), 1.25, 1.25);
  }
  painter.fillPath(fill, accent());
  painter.setPen(QPen(text_color(), 1.0));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(body);
  painter.drawLine(QPointF(box.left(), split), QPointF(box.right(), split));
  if (key != u"MMB" && key != u"Wheel") painter.drawLine(QPointF(box.center().x(), box.top()), QPointF(box.center().x(), split));
}

} // namespace

int input_glyph(QPainter* painter, const QFont& font, const QString& key,
                int x, int mid, Qt::KeyboardModifiers held, bool accent_keycaps) {
  const QFontMetrics cap_metrics(font);
  int cursor = x;
  if (mouse_key(key)) {
    if (painter) draw_mouse(*painter, key, QRectF(cursor + 0.5, mid - 6.5, 9, 13));
    cursor += 10 + 3;
  } else if (key == u"x2") {
    const QString label = QStringLiteral("×2");
    if (painter) {
      painter->setFont(font);
      painter->setPen(muted_color());
      painter->drawText(QRect(cursor - 2, 0, cap_metrics.horizontalAdvance(label) + 2, mid * 2),
                        Qt::AlignLeft | Qt::AlignVCenter, label);
    }
    cursor += cap_metrics.horizontalAdvance(label) + 3;
  } else {
    const QString label = cap_label(key);
    const int width = std::max(kCapHeight, cap_metrics.horizontalAdvance(label) + 8);
    if (painter) {
      const bool lit = modifier_of(key) != Qt::NoModifier && held.testFlag(modifier_of(key));
      const QRectF cap(cursor + 0.5, mid - kCapHeight / 2.0 + 0.5, width - 1, kCapHeight - 1);
      painter->setPen(QPen(lit || accent_keycaps ? accent() : cap_border(), 1.0));
      // The theme's recessed input tone keeps accent labels readable even in Slate.
      painter->setBrush(lit ? accent() : accent_keycaps ? theme_color(QColor("#171717")) : cap_fill());
      // The key-cap frame is interface chrome; the mouse glyph keeps its fixed icon shape.
      const auto* widget = dynamic_cast<const QWidget*>(painter->device());
      const qreal radius = ui_corner_radius(3, widget);
      painter->drawRoundedRect(cap, radius, radius);
      painter->setFont(font);
      painter->setPen(lit ? accent_text() : accent_keycaps ? accent() : strong_color());
      painter->drawText(cap, Qt::AlignCenter, label);
    }
    cursor += width + 3;
  }
  return cursor - x;
}

QString input_glyph_html(const QFont& font, const QString& key) {
  // Render at 2x for crisp keycaps on high-DPI displays; no retained theme pixels.
  constexpr int height = 20;
  const int width = input_glyph(nullptr, font, key, 0, height / 2);
  QImage image(width * 2, height * 2, QImage::Format_ARGB32_Premultiplied);
  image.setDevicePixelRatio(2);
  image.fill(Qt::transparent);
  QPainter painter(&image);
  painter.setRenderHint(QPainter::Antialiasing);
  input_glyph(&painter, font, key, 0, height / 2, Qt::NoModifier, true);
  painter.end();
  QByteArray bytes;
  QBuffer buffer(&bytes);
  buffer.open(QIODevice::WriteOnly);
  image.save(&buffer, "PNG");
  return QStringLiteral("<img width=\"%1\" height=\"%2\" alt=\"%3\" src=\"data:image/png;base64,%4\">")
      .arg(width).arg(height).arg(key.toHtmlEscaped(), QString::fromLatin1(bytes.toBase64()));
}
} // namespace vecto::ui::windows
