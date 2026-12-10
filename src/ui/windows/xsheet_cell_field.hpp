#pragma once
#include "../numeric_field.hpp"

#include <QtCore/QStringList>
#include <functional>
#include <optional>

namespace vecto::ui::windows {

// The Xsheet's active drawing cell: the shared scrub field over drawings 1 to the
// layer's drawing count, which also takes `-` (blank) and mouth chart phonemes as text.
class XsheetCellField final : public ScrubbableDoubleSpinBox {
 public:
  explicit XsheetCellField(QWidget* parent);
  using QAbstractSpinBox::lineEdit;
  // `label` names drawing n (1-based) as the cell shows it; no `drawing` shows an empty cell.
  void show_cell(int count, std::optional<int> drawing, QStringList phonemes, std::function<QString(int)> label);
  // The typed text, when it differs from what the cell showed.
  [[nodiscard]] std::optional<QString> typed_entry() const;
  // Shows the value of an empty cell once a scrub starts writing it.
  void reveal() { empty_value_.reset(); }

 protected:
  QValidator::State validate(QString& text, int& pos) const override;
  double valueFromText(const QString& text) const override;
  QString textFromValue(double number) const override;

 private:
  QStringList phonemes_;
  std::function<QString(int)> label_;
  QString shown_;
  // The value an empty cell holds without showing it.
  std::optional<double> empty_value_;
};

}  // namespace vecto::ui::windows
