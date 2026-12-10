#pragma once

#include "../numeric_field.hpp"
#include "property_reset.hpp"

#include <QtCore/QSignalBlocker>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyle>
#include <QtWidgets/QStyleOptionButton>

#include <array>
#include <optional>
#include <string>
#include <variant>

namespace vecto::ui::windows {

void paint_mixed_checkbox_stripes(QPainter& painter, QRect indicator);

// Canonical indeterminate checkbox. Every mixed Boolean presentation should use
// this control (or the same painter for a custom checkbox) so mixed state never
// relies on a platform-specific dash or color alone.
class MixedStateCheckBox final : public QCheckBox {
 public:
  explicit MixedStateCheckBox(QString text = {}, QWidget* parent = nullptr,
                              bool default_value = false);
  void setDefaultValue(bool value);
  void paintControl(QPainter& painter) const;

 protected:
  void nextCheckState() override;

  void paintEvent(QPaintEvent* event) override;
};

void paint_mixed_color_swatch(QPainter& painter, QRect bounds,
                                     int radius = 3);

class MixedColorButton final : public QPushButton {
 public:
  explicit MixedColorButton(QWidget* parent = nullptr);

  void setMixed(bool mixed);
  [[nodiscard]] bool mixed() const noexcept;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  bool mixed_{};
};

void set_numeric_mixed(QDoubleSpinBox& field, bool mixed,
                              std::optional<double> value = std::nullopt);

// Combo twin of set_numeric_mixed: shows the common choice at `index`, or an
// explicit mixed state (dash placeholder, no current item) without emitting an
// edit. A non-empty `mixed_description` is announced while mixed.
void set_combo_mixed(QComboBox& combo, bool mixed, int index = -1,
                            const QString& mixed_description = {},
                            const QString& placeholder = QString(QChar(0x2014)));

// Common-property form for string-valued choices stored as combo item data.
// A missing, mixed or non-string common value shows no current item.
template <typename Descriptor>
void set_combo_choice(QComboBox& combo, const Descriptor* property) {
  const bool mixed = property && property->mixed;
  int index = -1;
  if (!mixed && property && property->common_value) {
    if (const auto* value = std::get_if<std::string>(&*property->common_value))
      index = combo.findData(QString::fromStdString(*value));
  }
  set_combo_mixed(combo, mixed, index);
}

}  // namespace vecto::ui::windows
