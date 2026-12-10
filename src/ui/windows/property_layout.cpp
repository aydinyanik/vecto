#include "property_layout.hpp"
#include <algorithm>

namespace vecto::ui::windows {

void constrain_property_content(QWidget* widget) {
  if (!widget) return;
  // A combo owns a private popup layout whose size is managed by Qt. Applying
  // inspector minimum/top constraints to it collapses the list to one row.
  if (qobject_cast<QComboBox*>(widget)) return;
  if (auto* scroll = qobject_cast<QScrollArea*>(widget)) {
    scroll->setWidgetResizable(true);
    scroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    constrain_property_content(scroll->widget());
    return;
  }
  if (qobject_cast<QAbstractScrollArea*>(widget)) return;
  if (auto* layout = widget->layout(); layout && !qobject_cast<QStackedWidget*>(widget)) {
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    // A scroll-page host must fill its tab. Top-aligning it uses the cached
    // size hint of an idle-built empty page and can collapse the viewport.
    const bool scroll_host = layout->count() == 1 &&
        qobject_cast<QAbstractScrollArea*>(layout->itemAt(0)->widget());
    // Top-align inspector columns, not scroll hosts or horizontal control rows.
    const auto* box = qobject_cast<QBoxLayout*>(layout);
    if (scroll_host) layout->setAlignment({});
    else if (!box || (box->direction() != QBoxLayout::LeftToRight && box->direction() != QBoxLayout::RightToLeft))
      layout->setAlignment(Qt::AlignTop);
    if (auto* form = qobject_cast<QFormLayout*>(layout)) {
      form->setFormAlignment(Qt::AlignTop);
      form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    }
  }
  const auto children = widget->findChildren<QWidget*>(QString{}, Qt::FindDirectChildrenOnly);
  for (auto* child : children)
    if (!child->isWindow()) constrain_property_content(child);
}

void pair_property_rows(QVBoxLayout* layout, QWidget* first, QWidget* second, QWidget* third) {
  if (layout->indexOf(first) < 0 || layout->indexOf(second) < 0 ||
      (third && layout->indexOf(third) < 0)) return;
  int index = std::min(layout->indexOf(first), layout->indexOf(second));
  if (third) index = std::min(index, layout->indexOf(third));
  layout->removeWidget(first); layout->removeWidget(second);
  if (third) layout->removeWidget(third);
  auto* row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0); row->setSpacing(4);
  row->addWidget(first); row->addWidget(second);
  if (third) row->addWidget(third);
  layout->insertLayout(index, row);
}

}  // namespace vecto::ui::windows
