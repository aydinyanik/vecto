#include "product_dialog.hpp"

#include "../numeric_field.hpp"

#include <QtWidgets/QPushButton>

#include <cmath>

// Kept apart from product_dialog.cpp: the shared scrub field lives in the
// desktop widget library, which the file browser library does not include.
namespace vecto::ui::windows {

std::optional<int> prompt_integer(QWidget* parent, const QString& heading, const QString& label, int value,
                                  int minimum, int maximum, const QString& confirm_text) {
  ProductDialog dialog(parent, heading, label, DialogTone::question, u"hash");
  dialog.setObjectName(QStringLiteral("integerPromptDialog"));
  auto* field = new ScrubbableDoubleSpinBox(&dialog);
  field->setObjectName(QStringLiteral("dialogIntegerField"));
  field->setAccessibleName(label);
  field->setDecimals(0);
  field->setRange(minimum, maximum);
  field->setSingleStep(1);
  field->setValue(value);
  field->setMinimumWidth(200);
  dialog.add_body(field);
  auto* confirm = dialog.add_button(confirm_text, QDialog::Accepted, ProductDialog::ButtonRole::primary);
  confirm->setObjectName(QStringLiteral("dialogConfirm"));
  dialog.add_cancel_button();
  dialog.set_default_button(confirm);
  dialog.set_initial_focus(field);
  field->selectAll();
  if (dialog.exec() != QDialog::Accepted) return std::nullopt;
  return static_cast<int>(std::lround(field->value()));
}

}  // namespace vecto::ui::windows
