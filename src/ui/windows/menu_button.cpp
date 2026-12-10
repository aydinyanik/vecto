#include "menu_button.hpp"

namespace vecto::ui::windows {

namespace {
int popup_y(const QWidget& anchor, QSize popup_size) {
  bool upward = false;
  for (const QWidget* widget = &anchor; widget && !upward; widget = widget->parentWidget())
    upward = widget->property(kPopupsOpenUpward).toBool();
  return upward ? -2 - popup_size.height() : anchor.height() + 2;
}
}  // namespace

QPoint right_aligned_popup_position(const QWidget& anchor, QSize popup_size) {
  return anchor.mapToGlobal(QPoint(anchor.width() - popup_size.width(), popup_y(anchor, popup_size)));
}

QPoint left_aligned_popup_position(const QWidget& anchor, QSize popup_size) {
  return anchor.mapToGlobal(QPoint(0, popup_y(anchor, popup_size)));
}

MenuButton::MenuButton(QWidget* parent)
  : QToolButton(parent) {
  setProperty("dropdownControl", true);
  setProperty("lucideMenuButton", true);
  setPopupMode(QToolButton::InstantPopup);
  setToolButtonStyle(Qt::ToolButtonTextOnly);
}

QSize MenuButton::sizeHint() const {
  return {fontMetrics().horizontalAdvance(text()) + 42, 34};
}

void MenuButton::paintEvent(QPaintEvent*) {
  QStylePainter painter(this);
  QStyleOptionToolButton option;
  initStyleOption(&option);
  option.text.clear(); option.icon = {};
  option.features = QStyleOptionToolButton::None;
  option.subControls = QStyle::SC_ToolButton;
  painter.drawComplexControl(QStyle::CC_ToolButton, option);
  const auto color = palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled,
                                     QPalette::ButtonText);
  painter.setPen(color);
  painter.drawText(rect().adjusted(10, 0, -28, 0),
                   Qt::AlignLeft | Qt::AlignVCenter, text());
  painter.drawPixmap(dropdown_chevron_rect(*this).topLeft(),
                     dropdown_chevron_pixmap(*this));
}

}  // namespace vecto::ui::windows
