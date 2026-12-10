#include "interface_control_row.hpp"
#include <QtWidgets/QBoxLayout>
#include <QtGui/QResizeEvent>
#include <algorithm>

namespace vecto::ui::windows {
InterfaceControlRow::InterfaceControlRow(QWidget* first, QWidget* second, QWidget* parent) : QWidget(parent) {
  row_ = new QBoxLayout(QBoxLayout::LeftToRight, this);
  row_->setContentsMargins(0, 0, 0, 0);
  row_->setSizeConstraint(QLayout::SetNoConstraint);
  row_->setSpacing(6);
  row_->addWidget(first, 1);
  row_->addWidget(second, 1);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

QSize InterfaceControlRow::minimumSizeHint() const {
  return {std::max(row_->itemAt(0)->minimumSize().width(), row_->itemAt(1)->minimumSize().width()),
          row_->minimumSize().height()};
}

void InterfaceControlRow::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  const int pair_minimum = 2 * std::max(row_->itemAt(0)->minimumSize().width(), row_->itemAt(1)->minimumSize().width()) + row_->spacing();
  const auto direction = event->size().width() < std::max(420, pair_minimum)
      ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
  if (row_->direction() != direction) row_->setDirection(direction);
}
}  // namespace vecto::ui::windows
