#include "command_search_field.hpp"

namespace vecto::ui::windows {

CommandSearchField::CommandSearchField(QWidget* parent)
  : QLineEdit(parent) {
  setAttribute(Qt::WA_OpaquePaintEvent);
  // The native clear action positions a compact tool button. Inheriting the
  // shell's minimum height and padding enlarges it below that center line.
  setStyleSheet(QStringLiteral(
      "QLineEdit QToolButton{min-height:0;padding:0;border:0;background:transparent;}"
      "QLineEdit QToolButton:hover{background:#323539;}"
      "QLineEdit QToolButton:pressed{background:#3B3126;}"));
  update_icon_margin();
}

void CommandSearchField::paintEvent(QPaintEvent* event) {
  {
    // Cover newly exposed pixels, including the rounded field's corners,
    // with the header surface before the styled editor paints over it.
    QPainter background(this);
    background.fillRect(rect(), neutral_theme_color(QColor("#1C1F23")));
  }
  QLineEdit::paintEvent(event);
  QPainter painter(this);
  const int x = isRightToLeft() ? width()-24 : 8;
  if (icon_dpr_ != devicePixelRatioF()) {
    icon_dpr_ = devicePixelRatioF();
    icon_ = ui_icon(u"search", {16,16}, "#999999", icon_dpr_);
  }
  painter.translate(x,(height()-16)*0.5);
  icon_.paint(&painter, QRect(0,0,16,16), Qt::AlignCenter,
              isEnabled() ? QIcon::Normal : QIcon::Disabled);
}

void CommandSearchField::changeEvent(QEvent* event) {
  QLineEdit::changeEvent(event);
  if (event->type()==QEvent::LayoutDirectionChange) update_icon_margin();
}

void CommandSearchField::update_icon_margin() {
  setTextMargins(isRightToLeft() ? 0 : 26, 0, isRightToLeft() ? 26 : 0, 0);
}

}  // namespace vecto::ui::windows
