#include "typography_weight_control.hpp"

namespace vecto::ui::windows {

TypographyWeightControl::TypographyWeightControl(QWidget* parent)
  : ScrubbableDoubleSpinBox(parent) {
  setObjectName(QStringLiteral("fontWeight")); setAccessibleName(QStringLiteral("Font weight"));
  setDecimals(2); setRange(1, 1000); setSingleStep(1); setDefaultValue(400);
  setAbsoluteRangeScrub(true); setAlignment(Qt::AlignCenter);
  arrow_ = new QToolButton(this); arrow_->setAutoRaise(true);
  arrow_->setObjectName(QStringLiteral("fontWeightMenu"));
  arrow_->setIcon(ui_icon(u"chevron-down", {14,14}, "#92948C", devicePixelRatioF()));
  arrow_->setAccessibleName(QStringLiteral("Font-defined weights"));
  connect(arrow_, &QToolButton::clicked, this, [this] {
    ui::run_field_menu_command(this, this, [this] { showWeights(); });
  });
}

void TypographyWeightControl::setFontOptions(TypographyFontOptions options) {
  options_ = std::move(options);
  // Keep an out-of-axis authored request visible; edits still respect the
  // actual face's range. Playback must never rewrite or round that request.
  setRange(std::min(options_.minimum, value()), std::max(options_.maximum, value()));
  arrow_->setEnabled(!options_.weights.empty());
  setToolTip(typography_weight_description(options_));
  arrow_->setToolTip(toolTip());
  typingPresentationChanged();
}

double TypographyWeightControl::authoredValue(double value) const {
if (options_.variable) return std::clamp(value, options_.minimum, options_.maximum);
if (options_.weights.empty()) return value;
return std::ranges::min_element(options_.weights, [value](const auto& a, const auto& b) {
return std::abs(a.value - value) < std::abs(b.value - value);
})->value;
}

const TypographyFontOptions& TypographyWeightControl::fontOptions() const { return options_; }

bool TypographyWeightControl::preview_open() const { return menu_ && menu_->isVisible(); }

void TypographyWeightControl::dismiss() { if (menu_) menu_->hide(); }

QString TypographyWeightControl::textFromValue(double value) const {
  if (typingActive()) return ScrubbableDoubleSpinBox::textFromValue(value);
  for (const auto& weight : options_.weights) {
    if (value == weight.value) return weight.name;
  }

  // The shared compact display would show the axis value 571.75 as 571.8, a
  // different weight from the one authored, so this field keeps its own decimals.
  QString text = locale().toString(value, 'f', displayDecimals());
  const QString decimal = locale().decimalPoint();
  while (text.endsWith(QLatin1Char('0')) && text.contains(decimal)) text.chop(1);
  if (text.endsWith(decimal)) text.chop(decimal.size());
  return text;
}

QValidator::State TypographyWeightControl::validate(QString& text, int& position) const {
  for (const auto& weight : options_.weights) if (text == weight.name) return QValidator::Acceptable;
  return ScrubbableDoubleSpinBox::validate(text, position);
}

double TypographyWeightControl::valueFromText(const QString& text) const {
  for (const auto& weight : options_.weights) if (text == weight.name) return weight.value;
  return ScrubbableDoubleSpinBox::valueFromText(text);
}

void TypographyWeightControl::typingPresentationChanged() {
  if (!property("vectoMixed").toBool()) {
    const QSignalBlocker block(lineEdit()); lineEdit()->setText(textFromValue(value()));
  }
}

void TypographyWeightControl::resizeEvent(QResizeEvent* event) {
  ScrubbableDoubleSpinBox::resizeEvent(event);
  auto r = lineEdit()->geometry(); r.setRight(width() - 25); lineEdit()->setGeometry(r);
  arrow_->setGeometry(width() - 25, 2, 23, height() - 15);
}

int TypographyWeightControl::rangeTrackRight() const {
  // Stop the weight track before the chevron instead of running under it.
  return std::min(ScrubbableDoubleSpinBox::rangeTrackRight(), arrow_->x() - 6);
}

void TypographyWeightControl::stepBy(int steps) {
  if (options_.variable || options_.weights.empty()) { ScrubbableDoubleSpinBox::stepBy(steps); return; }
  auto found = std::ranges::min_element(options_.weights, [this](const auto& a, const auto& b) {
    return std::abs(a.value - value()) < std::abs(b.value - value());
  });
  const auto index = std::clamp(std::distance(options_.weights.begin(), found) + steps,
      std::ptrdiff_t{0}, static_cast<std::ptrdiff_t>(options_.weights.size() - 1));
  setValue(options_.weights[static_cast<std::size_t>(index)].value);
}

void TypographyWeightControl::showWeights() {
  if (menu_) { menu_->deleteLater(); menu_ = nullptr; }
  menu_ = new QMenu(this);
  for (const auto& weight : options_.weights) {
    auto* action = menu_->addAction(weight.name + QStringLiteral(" · ") + QString::number(weight.value));
    action->setCheckable(true); action->setChecked(!property("vectoMixed").toBool() && value() == weight.value);
    connect(action, &QAction::triggered, this, [this, next = weight.value] {
      ui::run_field_menu_command(this, this, [this, next] {
        setProperty("vectoMixed", false); setSpecialValueText({});
        const auto old = value(); setValue(next); if (old == next) Q_EMIT valueChanged(next);
        Q_EMIT editingFinished();
      });
    });
  }
  menu_->popup(mapToGlobal(QPoint(0, height())));
}

}  // namespace vecto::ui::windows
