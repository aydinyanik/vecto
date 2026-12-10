#include "attribute_list_row.hpp"

#include "ui_theme_colors.hpp"

#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>

#include <utility>

namespace vecto::ui::windows {
namespace {

// The active row's outline, readable on every theme. It is a layer above the row's labels and
// buttons (which paint their own backgrounds) and lets every click through.
class AttributeListRowOutline final : public QWidget {
 public:
  AttributeListRowOutline(QColor color, QWidget* parent) : QWidget(parent), color_(color) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // Without a colour of its own the outline takes the theme's accent, read at paint time so a
    // live theme change repaints it right.
    const auto color = color_.isValid() ? color_ : theme_color(QColor(QStringLiteral("#DFAD78")), this);
    painter.setPen(QPen(color, 1.5));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75), 4, 4);
  }

 private:
  QColor color_;
};

}  // namespace

AttributeListRow::AttributeListRow(QColor bar, QColor outline, std::function<void(Qt::KeyboardModifiers)> pressed,
                                   QWidget* parent)
    : QWidget(parent), bar_(bar), pressed_(std::move(pressed)), outline_(new AttributeListRowOutline(outline, this)) {
  outline_->hide();
}

void AttributeListRow::set_active(bool active) {
  if (active_ == active) return;
  active_ = active;
  outline_->setVisible(active);
  outline_->raise();
  update();
}

void AttributeListRow::set_selected(bool selected) {
  if (selected_ == selected) return;
  selected_ = selected;
  update();
}

void AttributeListRow::set_double_clicked(std::function<void()> double_clicked) {
  double_clicked_ = std::move(double_clicked);
}

void AttributeListRow::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  if (selected_) {
    // The theme's Selection colour, as selected rows in the Object Manager.
    painter.setBrush(theme_color(QColor(QStringLiteral("#443628")), this));
    painter.drawRoundedRect(QRectF(rect()), 4, 4);
  }
  if (bar_.isValid()) {
    painter.setBrush(bar_);
    painter.drawRoundedRect(QRectF(3, 4, active_ ? 5 : 3, height() - 8), 2, 2);
  }
}

void AttributeListRow::resizeEvent(QResizeEvent* event) {
  outline_->setGeometry(rect());
  outline_->raise();
  QWidget::resizeEvent(event);
}

void AttributeListRow::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) return QWidget::mousePressEvent(event);
  pressed_(event->modifiers());
  event->accept();
}

void AttributeListRow::mouseDoubleClickEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || !double_clicked_) return QWidget::mouseDoubleClickEvent(event);
  double_clicked_();
  event->accept();
}

}  // namespace vecto::ui::windows
