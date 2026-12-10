#include "mixed_value_widgets.hpp"
#include "ui_theme_colors.hpp"

#include <algorithm>

namespace vecto::ui::windows {

void paint_mixed_checkbox_stripes(QPainter& painter, QRect indicator) {
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  const QRectF box = QRectF(indicator).adjusted(1.5, 1.5, -1.5, -1.5);
  const qreal radius = ui_corner_radius(2.5);
  QPainterPath clip;
  clip.addRoundedRect(box, radius, radius);
  painter.setClipPath(clip);
  painter.fillRect(box, theme_color(QColor(QStringLiteral("#171815"))));
  painter.setPen(QPen(theme_color(QColor(QStringLiteral("#E48A3A"))), 2.2,
                      Qt::SolidLine, Qt::SquareCap));
  for (int offset = -indicator.height(); offset < indicator.width() + indicator.height();
       offset += 5) {
    painter.drawLine(indicator.left() + offset, indicator.bottom(),
                     indicator.left() + offset + indicator.height(), indicator.top());
  }
  painter.setClipping(false);
  painter.setPen(QPen(control_border_color(theme_color(QColor(QStringLiteral("#F0A15C")))), 1.2));
  painter.setBrush(Qt::NoBrush);
  painter.drawRoundedRect(box, radius, radius);
  painter.restore();
}

MixedStateCheckBox::MixedStateCheckBox(QString text, QWidget* parent,
                            bool default_value)
  : QCheckBox(std::move(text), parent) {
  setTristate(true);
  setChecked(default_value);
  setDefaultValue(default_value);
}

void MixedStateCheckBox::setDefaultValue(bool value) { bind_check_default(this, value); }

void MixedStateCheckBox::nextCheckState() {
  setCheckState(checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
}

void MixedStateCheckBox::paintEvent(QPaintEvent*) { QPainter painter(this); paintControl(painter); }
void MixedStateCheckBox::paintControl(QPainter& painter) const {
  QStyleOptionButton option;
  initStyleOption(&option);
  // The interface style dims a disabled box but keeps its caption's colour: fade the whole
  // control, in every theme, so a switch without effect reads as one.
  if (!isEnabled()) painter.setOpacity(.55);
  if (checkState() != Qt::PartiallyChecked) { style()->drawControl(QStyle::CE_CheckBox, &option, &painter, this); return; }
  option.state &= ~(QStyle::State_NoChange | QStyle::State_On);
  option.state |= QStyle::State_Off;
  style()->drawControl(QStyle::CE_CheckBox, &option, &painter, this);
  const QRect indicator = style()->subElementRect(
      QStyle::SE_CheckBoxIndicator, &option, this);
  paint_mixed_checkbox_stripes(painter, indicator);
}

void paint_mixed_color_swatch(QPainter& painter, QRect bounds,
                                     int radius) {
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  QPainterPath clip;
  clip.addRoundedRect(QRectF(bounds), radius, radius);
  painter.setClipPath(clip);
  static constexpr std::array<const char*, 6> colors{
      "#E85D4A", "#3CA66B", "#4C8DFF", "#E7B84B", "#B45BE0", "#35B9C8"};
  constexpr int columns = 3;
  constexpr int rows = 2;
  const int cell_width = (bounds.width() + columns - 1) / columns;
  const int cell_height = (bounds.height() + rows - 1) / rows;
  for (int row = 0; row < rows; ++row) {
    for (int column = 0; column < columns; ++column) {
      const int index = row * columns + column;
      painter.fillRect(QRect(bounds.left() + column * cell_width,
                             bounds.top() + row * cell_height,
                             cell_width, cell_height),
                       QColor(QString::fromLatin1(colors[index])));
    }
  }
  // A dark checker overlay makes the state recognizable even without color.
  painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
  painter.fillRect(QRect(bounds.left() + cell_width, bounds.top(), cell_width,
                         cell_height), QColor(28, 29, 27, 80));
  painter.fillRect(QRect(bounds.left(), bounds.top() + cell_height, cell_width,
                         cell_height), QColor(28, 29, 27, 80));
  painter.setClipping(false);
  painter.setPen(QPen(control_border_color(theme_color(QColor(QStringLiteral("#D9A06D")))), 1.2));
  painter.setBrush(Qt::NoBrush);
  painter.drawRoundedRect(QRectF(bounds).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
  painter.restore();
}

MixedColorButton::MixedColorButton(QWidget* parent)
  : QPushButton(parent) {}

void MixedColorButton::setMixed(bool mixed) {
  mixed_ = mixed;
  setAccessibleDescription(mixed ? QStringLiteral("Multiple color values") : QString{});
  update();
}

bool MixedColorButton::mixed() const noexcept { return mixed_; }

void MixedColorButton::paintEvent(QPaintEvent* event) {
  QPushButton::paintEvent(event);
  if (!mixed_) return;
  QPainter painter(this);
  const QRect swatch(8, (height() - 18) / 2, 34, 18);
  paint_mixed_color_swatch(painter, swatch, qRound(ui_corner_radius(3, this)));
  painter.setPen(QColor(QStringLiteral("#D8D9D4")));
  painter.drawText(QRect(50, 0, width() - 58, height()),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("Multiple colors"));
}

void set_numeric_mixed(QDoubleSpinBox& field, bool mixed,
                              std::optional<double> value) {
  const QSignalBlocker blocker(&field);
  // A Solved Camera channel shows the solve's result, not the base value the panels pass
  // (solved_camera_field.hpp; published by its AnimationKeyButton).
  if (field.property("solvedField").toBool()) {
    const auto solved = field.property("solvedValue");
    mixed = !solved.isValid();
    value = mixed ? std::nullopt : std::optional{solved.toDouble()};
  }
  field.setProperty("vectoMixed", mixed);
  field.setSpecialValueText(mixed ? QStringLiteral("—") : QString{});
  auto description = mixed ? QStringLiteral("Multiple numeric values") : QString{};
  // Panels refresh mixed values before or after their animation bindings. Retain
  // the binding's current feedback in either order, including an unchanged key state.
  const auto animation = field.property("animationStatusTip").toString();
  if (!animation.isEmpty()) description += QStringLiteral("\n") + animation;
  if (field.accessibleDescription() != description) field.setAccessibleDescription(description);
  // QDoubleSpinBox::setValue repaints even when nothing changed, and every repaint commits the
  // window. Skip it only when the field already shows this value, so a refresh still replaces
  // the text of an abandoned or rejected edit.
  const double target = value.value_or(field.minimum());
  const double rounded = std::clamp(QString::number(target, 'f', field.decimals()).toDouble(),
                                    field.minimum(), field.maximum());
  const QString shown = field.prefix() + field.textFromValue(rounded) + field.suffix();
  const bool special = !field.specialValueText().isEmpty() && rounded == field.minimum();
  if (rounded != field.value() || field.text() != (special ? field.specialValueText() : shown))
    field.setValue(target);
}

void set_combo_mixed(QComboBox& combo, bool mixed, int index,
                            const QString& mixed_description,
                            const QString& placeholder) {
  const QSignalBlocker blocker(&combo);
  combo.setProperty("vectoMixed", mixed);
  combo.setPlaceholderText(mixed ? placeholder : QString{});
  combo.setCurrentIndex(mixed ? -1 : index);
  if (!mixed_description.isEmpty())
    combo.setAccessibleDescription(mixed ? mixed_description : QString{});
}

}  // namespace vecto::ui::windows
