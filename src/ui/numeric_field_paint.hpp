#pragma once
#include <QtGui/QPainter>
#include <QtWidgets/QWidget>
#include <memory>
#include "vecto/core/length_unit.hpp"
#include <optional>

namespace vecto::ui {
class ScrubbableDoubleSpinBox;
struct NumericFieldUnits {
  std::optional<core::LengthUnit> unit;
  double pixels_per_value{1.0};
  // Shown after the value, like a field's suffix (" %" on percent rows).
  QString suffix{};
  bool operator==(const NumericFieldUnits&) const = default;
};
// One unbound style probe per view, never an idle widget per painted row.
class NumericFieldPainter {
 public:
  explicit NumericFieldPainter(QWidget& theme);
  ~NumericFieldPainter();
  void refreshTheme();
  void paint(QPainter& painter, QRect rect, const QString& label, double value,
      double minimum, double maximum, int decimals, bool enabled, bool mixed, bool auxiliary = false,
      NumericFieldUnits units = {});
 private:
  std::unique_ptr<ScrubbableDoubleSpinBox> probe_;
  QWidget* auxiliary_{};
};
QFont numeric_label_font(QFont font);
QColor numeric_disabled_color(const QWidget& widget, const QColor& dark,
    const QColor& canonical, float amount = .6f);
void paint_numeric_label(QPainter& painter, const QWidget& theme, QRect rect,
    const QString& label, bool enabled, bool compact);
void paint_numeric_range(QPainter& painter, const QWidget& theme, QSize size,
    int right, double value, double low, double high, bool enabled, bool mixed, bool hovered);
}
