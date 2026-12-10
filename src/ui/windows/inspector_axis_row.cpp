#include "inspector_axis_row.hpp"

#include <QHBoxLayout>
#include <QWidget>

namespace vecto::ui::windows {

void fill_axis_row(QWidget& row, std::initializer_list<QWidget*> fields) {
  auto* layout = new QHBoxLayout(&row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);
  QWidget* previous{};
  for (auto* field : fields) {
    layout->addWidget(field, 1);
    // Fields forward focus to their editors; setTabOrder follows the proxies.
    if (previous) QWidget::setTabOrder(previous, field);
    previous = field;
  }
}

}  // namespace vecto::ui::windows
