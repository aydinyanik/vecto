#include "xsheet_cell_field.hpp"

#include <QtCore/QSignalBlocker>
#include <utility>

namespace vecto::ui::windows {
namespace {
std::optional<int> leading_number(const QString& text) {
  qsizetype digits = 0;
  while (digits < text.size() && text[digits].isDigit()) ++digits;
  bool ok = false;
  const int number = text.left(digits).toInt(&ok);
  return ok ? std::optional<int>(number) : std::nullopt;
}
}  // namespace

XsheetCellField::XsheetCellField(QWidget* parent) : ScrubbableDoubleSpinBox(parent) {
  setObjectName(QStringLiteral("xsheetCellField"));
  setAccessibleName(QStringLiteral("Drawing"));
  setMinimumHeight(0);
  setDecimals(0);
  setSingleStep(1);
  setScrubSnapsToStep(true);
  setKeyboardTracking(false);
  // An 18 px row has no room under the number for the range track or label margins.
  setRangeIndicatorVisible(false);
  setCompactLayout(true);
  lineEdit()->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
}

void XsheetCellField::show_cell(int count, std::optional<int> drawing, QStringList phonemes, std::function<QString(int)> label) {
  const QSignalBlocker block(this);
  phonemes_ = std::move(phonemes);
  label_ = std::move(label);
  setRange(1, std::max(1, count));
  setEnabled(count > 0);
  setValue(drawing.value_or(1));
  empty_value_ = drawing ? std::nullopt : std::optional<double>(value());
  shown_ = textFromValue(value());
  lineEdit()->setText(shown_);
}

std::optional<QString> XsheetCellField::typed_entry() const {
  const auto text = lineEdit()->text().trimmed();
  if (!typingActive() || text == shown_ || text.isEmpty()) return std::nullopt;
  return text;
}

QValidator::State XsheetCellField::validate(QString& text, int&) const {
  const auto input = text.trimmed();
  if (input.isEmpty()) return QValidator::Intermediate;
  if (input == QStringLiteral("-") || input == textFromValue(value())) return QValidator::Acceptable;
  bool numeric = false;
  const int number = input.toInt(&numeric);
  if (numeric) return number >= minimum() && number <= maximum() ? QValidator::Acceptable : QValidator::Intermediate;
  for (const auto& phoneme : phonemes_) {
    if (phoneme.compare(input, Qt::CaseInsensitive) == 0) return QValidator::Acceptable;
    if (phoneme.startsWith(input, Qt::CaseInsensitive)) return QValidator::Intermediate;
  }
  return QValidator::Invalid;
}

double XsheetCellField::valueFromText(const QString& text) const {
  const auto number = leading_number(text.trimmed());
  return number ? std::clamp<double>(*number, minimum(), maximum()) : value();
}

QString XsheetCellField::textFromValue(double number) const {
  if (empty_value_ && number == *empty_value_) return {};
  return label_ ? label_(int(number)) : QString::number(int(number));
}

}  // namespace vecto::ui::windows
