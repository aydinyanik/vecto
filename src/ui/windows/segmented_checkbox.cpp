#include "segmented_checkbox.hpp"
#include "ui_theme.hpp"
#include "ui_theme_colors.hpp"
#include "ui_theme_palette.hpp"
#include <algorithm>

namespace vecto::ui::windows {

SegmentedCheckBox::SegmentedCheckBox(QString text, Edge edge, QWidget* parent)
  : QCheckBox(std::move(text), parent), edge_(edge) {
  setFocusPolicy(Qt::StrongFocus);
  setFixedSize(34, 34);
}

void SegmentedCheckBox::setIconName(QString name) { icon_name_ = std::move(name); update(); }

bool SegmentedCheckBox::hitButton(const QPoint& point) const { return rect().contains(point); }

void SegmentedCheckBox::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setClipRect(rect());
  const bool checked = isChecked();
  const bool highlight = isEnabled() &&
      ((checked && underMouse()) || (hasFocus() && keyboard_focus_));
  const bool light = is_light_theme(effective_ui_theme(this));
  // Application dialogs use the accent-filled face: amber with dark semibold ink.
  const bool accent_face = window() && window()->property("_vectoAccentSegments").toBool();
  QColor fill(checked ? (highlight ? "#60472F" : "#503B29")
                      : (highlight ? "#30312E" : "#242522"));
  if (accent_face) fill = QColor(checked ? (highlight ? "#E09A5D" : "#D48643")
                                         : (highlight ? "#202020" : "#171717"));
  if (!isEnabled()) fill = QColor("#20211E");
  painter.setBrush(theme_color(fill, this));
  painter.setPen(QPen(control_border_color(theme_color(QColor(accent_face ? "#363636" : "#555650"), this), this), 1.0));
  QRectF face = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  const qreal radius = ui_corner_radius(6, this);
  // Extend inner ends past the clip so only the group's outer corners round.
  const qreal overhang = std::max<qreal>(6, radius);
  if (edge_ != Edge::left) face.adjust(-overhang, 0, 0, 0);
  if (edge_ != Edge::right) face.adjust(0, 0, overhang, 0);
  painter.drawRoundedRect(face, radius, radius);
  if (edge_ != Edge::right)
    painter.drawLine(QPointF(width() - 0.5, 0.5), QPointF(width() - 0.5, height() - 0.5));
  QColor ink = theme_ink_color(QColor(!isEnabled() ? "#75766F" : checked ? "#F0AC65" : "#C7C1B8"), this);
  // Light themes fill the checked face with a pale selection; keep its label dark.
  if (isEnabled() && checked && light) ink = theme_color(QColor("#CCCCCC"), this);
  if (isEnabled() && accent_face) {
    ink = theme_color(QColor("#CCCCCC"), this);
    // Same ink rule as dialog primary buttons (product_dialog.cpp).
    if (checked && theme_color(QColor("#D48643"), this).lightnessF() <= .5f) ink = QColor(Qt::white);
    else if (checked && !light) ink = theme_color(QColor("#000000"), this);
  }
  const auto color = ink.name().toLatin1();
  if (!icon_name_.isEmpty()) {
    painter.drawPixmap((width() - 18) / 2, (height() - 18) / 2,
        ui_icon_pixmap(icon_name_, {18, 18}, color, devicePixelRatioF()));
  } else {
    painter.setPen(ink);
    auto label_font = font();
    if (accent_face && checked) label_font.setWeight(QFont::DemiBold);
    painter.setFont(label_font);
    painter.drawText(rect(), Qt::AlignCenter | Qt::TextSingleLine, text());
  }
}

void SegmentedCheckBox::focusInEvent(QFocusEvent* event) {
  keyboard_focus_ = event->reason() == Qt::TabFocusReason ||
                    event->reason() == Qt::BacktabFocusReason ||
                    event->reason() == Qt::ShortcutFocusReason;
  QCheckBox::focusInEvent(event);
  update();
}

void SegmentedCheckBox::focusOutEvent(QFocusEvent* event) {
  keyboard_focus_ = false;
  QCheckBox::focusOutEvent(event);
  update();
}

void SegmentedCheckBox::mousePressEvent(QMouseEvent* event) {
  keyboard_focus_ = false;
  QCheckBox::mousePressEvent(event);
  update();
}

}  // namespace vecto::ui::windows
