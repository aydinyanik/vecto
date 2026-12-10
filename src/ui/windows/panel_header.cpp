#include "panel_header.hpp"

namespace vecto::ui::windows {

PanelHeader::PanelHeader(QStringView icon, QString text, QWidget* parent)
  : QWidget(parent), icon_(icon.toString()), text_(std::move(text)) {
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setAccessibleName(text_);
}

void PanelHeader::setText(QString text) {
  if (text_ == text) return;
  text_ = std::move(text);
  setAccessibleName(text_);
  update();
}

const QString& PanelHeader::text() const noexcept { return text_; }

const QString& PanelHeader::iconName() const noexcept { return icon_; }

QSize PanelHeader::sizeHint() const { return {180, 26}; }

void PanelHeader::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const QSize icon_size{17, 17};
  const QPixmap icon = ui_icon_pixmap(icon_, icon_size, QByteArrayLiteral("#AEB2AD"),
                                      devicePixelRatioF());
  painter.drawPixmap(2, (height() - icon_size.height()) / 2, icon);
  QFont title_font = font();
  title_font.setWeight(QFont::DemiBold);
  painter.setFont(title_font);
  painter.setPen(QColor(QStringLiteral("#D1D3CF")));
  painter.drawText(QRect(27, 0, std::max(0, width() - 27), height()),
                   Qt::AlignLeft | Qt::AlignVCenter, text_);
}

}  // namespace vecto::ui::windows
