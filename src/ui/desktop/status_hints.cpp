#include "status_hints.hpp"
#include "../windows/input_glyphs.hpp"

#include "../windows/ui_theme_colors.hpp"

#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QApplication>

#include <algorithm>

namespace vecto_desktop {

namespace {
using vecto::ui::windows::neutral_theme_color;
using vecto::ui::windows::theme_color;

constexpr int kMargin = 8;
constexpr int kHintGap = 14;

// Canonical Dark colors, translated for the active Interface theme at paint time.
QColor text_color() { return neutral_theme_color(QColor(0xC7, 0xC1, 0xB8)); }
QColor strong_color() { return neutral_theme_color(QColor(0xD9, 0xDB, 0xD4)); }
QColor muted_color() { return neutral_theme_color(QColor(0x85, 0x89, 0x84)); }
QColor accent_text() { return neutral_theme_color(QColor(0x19, 0x1A, 0x18)); }
QColor tone_color(StatusTone tone) {
  return tone == StatusTone::error ? theme_color(QColor(0xFF, 0x6B, 0x6B))
      : tone == StatusTone::warning ? theme_color(QColor(0xFF, 0xB1, 0x6A)) : strong_color();
}

struct Fonts {
  QFont text, cap, tool;
  explicit Fonts(const QFont& base) : text(base), cap(base), tool(base) {
    text.setPixelSize(11);
    cap.setPixelSize(10);
    tool.setPixelSize(11);
    tool.setWeight(QFont::DemiBold);
  }
};

// Lays out (and with a painter, draws) one hint at x; returns its width.
int place_hint(QPainter* painter, const Fonts& fonts, const StatusHint& hint, int x, int mid,
               Qt::KeyboardModifiers held) {
  const QFontMetrics text_metrics(fonts.text);
  int cursor = x;
  for (const auto& key : hint.keys) {
    cursor += vecto::ui::windows::input_glyph(painter, fonts.cap, key, cursor, mid, held);
  }
  cursor += 2;
  if (painter) {
    painter->setFont(fonts.text);
    painter->setPen(text_color());
    painter->drawText(QRect(cursor, 0, text_metrics.horizontalAdvance(hint.action) + 2, mid * 2),
                      Qt::AlignLeft | Qt::AlignVCenter, hint.action);
  }
  return cursor + text_metrics.horizontalAdvance(hint.action) - x;
}

// A filled warning triangle or error disc with an exclamation mark.
void draw_tone(QPainter& painter, StatusTone tone, QRectF box) {
  QPainterPath shape;
  if (tone == StatusTone::warning) {
    shape.moveTo(box.center().x(), box.top());
    shape.lineTo(box.right(), box.bottom());
    shape.lineTo(box.left(), box.bottom());
    shape.closeSubpath();
  } else {
    shape.addEllipse(box);
  }
  painter.fillPath(shape, tone_color(tone));
  painter.setPen(QPen(accent_text(), 1.4, Qt::SolidLine, Qt::RoundCap));
  const double x = box.center().x();
  const double top = box.top() + box.height() * (tone == StatusTone::warning ? 0.38 : 0.25);
  painter.drawLine(QPointF(x, top), QPointF(x, box.top() + box.height() * 0.62));
  painter.drawPoint(QPointF(x, box.top() + box.height() * 0.8));
}
}  // namespace

StatusHints::StatusHints(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("StatusHints"));
  setAccessibleName(QStringLiteral("Global status and jobs"));
  qApp->installEventFilter(this);
}

void StatusHints::set_hints(const QString& tool, std::vector<StatusHint> hints) {
  if (tool == tool_ && hints == hints_) return;
  tool_ = tool;
  hints_ = std::move(hints);
  described();
}

void StatusHints::set_message(const QString& message, StatusTone tone) {
  if (message == message_ && tone == tone_) return;
  message_ = message;
  tone_ = tone;
  described();
}

void StatusHints::described() {
  QStringList lines;
  if (!message_.isEmpty()) lines << message_;
  if (!tool_.isEmpty()) lines << tool_;
  for (const auto& hint : hints_) lines << hint.keys.join(QLatin1Char('+')) + QStringLiteral(": ") + hint.action;
  setToolTip(lines.join(QLatin1Char('\n')));
  setAccessibleDescription(lines.join(QStringLiteral(" · ")));
  update();
}

bool StatusHints::eventFilter(QObject* watched, QEvent* event) {
  auto held = held_;
  if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
    const auto* key = static_cast<QKeyEvent*>(event);
    const auto flag = key->key() == Qt::Key_Shift ? Qt::ShiftModifier
        : key->key() == Qt::Key_Control ? Qt::ControlModifier
        : key->key() == Qt::Key_Alt ? Qt::AltModifier : Qt::NoModifier;
    if (flag != Qt::NoModifier) held.setFlag(flag, event->type() == QEvent::KeyPress);
  } else if (event->type() == QEvent::ApplicationStateChange && watched == qApp &&
             QGuiApplication::applicationState() != Qt::ApplicationActive) {
    held = {};
  }
  if (held != held_) {
    held_ = held;
    if (isVisible()) update();
  }
  return false;
}

void StatusHints::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const Fonts fonts(font());
  const QFontMetrics text_metrics(fonts.text), tool_metrics(fonts.tool);
  const int mid = height() / 2;
  const int tool_width = tool_.isEmpty() ? 0 : tool_metrics.horizontalAdvance(tool_) + kHintGap;
  int hints_width = tool_width;
  for (const auto& hint : hints_) hints_width += place_hint(nullptr, fonts, hint, 0, mid, held_) + kHintGap;

  // The message keeps at least 60% of the strip; otherwise hints come first.
  int message_left = width() - kMargin;
  if (!message_.isEmpty()) {
    const int icon = tone_ == StatusTone::info ? 0 : 16;
    const int room = std::max(width() * 3 / 5, width() - 2 * kMargin - hints_width - kHintGap);
    const QString text = text_metrics.elidedText(message_, Qt::ElideRight, std::max(0, room - icon));
    const int text_width = text_metrics.horizontalAdvance(text);
    message_left = width() - kMargin - text_width - icon;
    if (icon) draw_tone(painter, tone_, QRectF(message_left, mid - 6, 12, 12));
    painter.setFont(fonts.text);
    painter.setPen(tone_color(tone_));
    painter.drawText(QRect(message_left + icon, 0, text_width + 2, height()), Qt::AlignLeft | Qt::AlignVCenter, text);
  }

  int x = kMargin;
  const int limit = message_left - kHintGap;
  if (!tool_.isEmpty() && x + tool_width - kHintGap <= limit) {
    painter.setFont(fonts.tool);
    painter.setPen(strong_color());
    painter.drawText(QRect(x, 0, tool_width, height()), Qt::AlignLeft | Qt::AlignVCenter, tool_);
    x += tool_width;
  }
  for (const auto& hint : hints_) {
    const int width = place_hint(nullptr, fonts, hint, x, mid, held_);
    if (x + width > limit) break;
    place_hint(&painter, fonts, hint, x, mid, held_);
    x += width + kHintGap;
  }
}

}  // namespace vecto_desktop
