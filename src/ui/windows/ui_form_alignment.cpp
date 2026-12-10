#include "ui_form_alignment.hpp"

namespace vecto::ui::windows {

FormLabelAlignment::FormLabelAlignment(QFormLayout& form)
  : QObject(&form), form_(form) {
  setObjectName(QStringLiteral("vectoFormLabelAlignment"));
  if (auto* owner = form.parentWidget()) owner->installEventFilter(this);
  refresh();
}

bool FormLabelAlignment::eventFilter(QObject*, QEvent* event) {
  if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::StyleChange ||
      event->type() == QEvent::FontChange) refresh();
  return false;
}

void FormLabelAlignment::refresh() {
  for (int row = 0; row < form_.rowCount(); ++row) {
    auto* label_item = form_.itemAt(row, QFormLayout::LabelRole);
    auto* field_item = form_.itemAt(row, QFormLayout::FieldRole);
    auto* label = label_item ? label_item->widget() : nullptr;
    if (!label || !field_item) continue;
    // Match the editor's preferred row height without making the label
    // expansive: expanding labels disable QFormLayout's bottom stretch
    // and spread otherwise fixed-height rows across the panel.
    auto policy = label->sizePolicy();
    if (policy.verticalPolicy() != QSizePolicy::Preferred) {
      policy.setVerticalPolicy(QSizePolicy::Preferred);
      label->setSizePolicy(policy);
    }
    const int minimum = std::max(label->minimumSizeHint().height(), field_item->sizeHint().height());
    if (label->minimumHeight() != minimum) label->setMinimumHeight(minimum);
    const int maximum = std::max(minimum, field_item->maximumSize().height());
    if (label->maximumHeight() != maximum) label->setMaximumHeight(maximum);
  }
}

void prepare_form_label_alignment(QLayout* layout) {
  if (!layout) return;
  if (auto* form = qobject_cast<QFormLayout*>(layout);
      form && !form->findChild<QObject*>(QStringLiteral("vectoFormLabelAlignment"), Qt::FindDirectChildrenOnly))
    new FormLabelAlignment(*form);
  for (int index = 0; index < layout->count(); ++index)
    if (auto* child = layout->itemAt(index)->layout()) prepare_form_label_alignment(child);
}

void align_form_labels(QWidget* widget) {
  prepare_form_label_alignment(widget->layout());
  if (auto* parent = widget->parentWidget()) prepare_form_label_alignment(parent->layout());
}

}  // namespace vecto::ui::windows
