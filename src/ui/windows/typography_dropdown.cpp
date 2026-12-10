#include "typography_dropdown.hpp"

namespace vecto::ui::windows {

void paint_typography_value(QPainter& painter, const QWidget& widget,
                                  const QString& label, const QString& value) {
  const auto color=widget.palette().color(widget.isEnabled() ? QPalette::Active : QPalette::Disabled,
                                         QPalette::ButtonText);
  int left=12;
  if (!label.isEmpty()) {
    auto font=QApplication::font(); font.setPixelSize(10); font.setWeight(QFont::DemiBold);
    painter.setFont(font); painter.setPen(QColor(widget.isEnabled() ? "#92948C" : "#666861"));
    const int label_width=QFontMetrics(font).horizontalAdvance(label);
    painter.drawText(QRect(left,0,label_width,widget.height()),Qt::AlignVCenter,label);
    left+=label_width+12;
  }
  painter.setFont(widget.font()); painter.setPen(color);
  const QRect value_rect(left,0,std::max(0,widget.width()-left-30),widget.height());
  painter.drawText(value_rect,Qt::AlignVCenter,
      QFontMetrics(widget.font()).elidedText(value,Qt::ElideRight,value_rect.width()));
}

TypographyFamilyButton::TypographyFamilyButton(bool compact,QWidget* parent)
  : QToolButton(parent),compact_(compact) {
  setProperty("dropdownControl", true);
}

QSize TypographyFamilyButton::sizeHint() const { return {compact_ ? 208 : 170,34}; }

void TypographyFamilyButton::paintEvent(QPaintEvent*) {
  QStylePainter painter(this); QStyleOptionToolButton option; initStyleOption(&option);
  option.text.clear(); option.icon={}; option.features=QStyleOptionToolButton::None;
  option.subControls=QStyle::SC_ToolButton;
  painter.drawComplexControl(QStyle::CC_ToolButton,option);
  paint_typography_value(painter,*this,compact_ ? QStringLiteral("FAMILY") : QString{},text());
  painter.drawPixmap(dropdown_chevron_rect(*this).topLeft(),
                     dropdown_chevron_pixmap(*this));
}

TypographyComboBox::TypographyComboBox(QString inline_label,QWidget* parent)
  : QComboBox(parent),label_(std::move(inline_label)) {
  connect(this,&QComboBox::activated,this,[this](int) { accepted_=true; });
  connect(this,&QComboBox::highlighted,this,[this](int index) {
    if (open_ && !accepted_ && preview) preview(index);
  });
}

bool TypographyComboBox::preview_open() const { return open_; }

void TypographyComboBox::showPopup() {
  if (open_) return;
  if (begin && !begin()) return;
  accepted_=false; open_=true; ++serial_;
  QComboBox::showPopup();
}

void TypographyComboBox::hidePopup() {
  QComboBox::hidePopup();
  const auto serial=serial_;
  QTimer::singleShot(0,this,[this,serial] {
    if (serial!=serial_ || !open_) return;
    open_=false;
    if (!accepted_ && cancel) cancel();
    if (dismissed) dismissed();
  });
}

void TypographyComboBox::paintEvent(QPaintEvent* event) {
  if (label_.isEmpty()) { QComboBox::paintEvent(event); return; }
  QStylePainter painter(this); QStyleOptionComboBox option; initStyleOption(&option);
  option.currentText.clear(); option.currentIcon={};
  option.subControls=QStyle::SC_ComboBoxFrame;
  painter.drawComplexControl(QStyle::CC_ComboBox,option);
  paint_typography_value(painter,*this,label_,currentIndex()<0 ? placeholderText() : currentText());
}

void TypographyComboBox::wheelEvent(QWheelEvent* event) {
  // Avoid committing an unseen face while merely scrolling the toolbar/page.
  event->ignore();
}

}  // namespace vecto::ui::windows
