#include "numeric_field_paint.hpp"
#include "numeric_field.hpp"
#include <QtWidgets/QStyleOptionSpinBox>
#include <QtGui/QTextLayout>
#include "windows/ui_theme.hpp"
#include "windows/ui_theme_palette.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::ui {
NumericFieldPainter::NumericFieldPainter(QWidget& theme) : probe_(std::make_unique<ScrubbableDoubleSpinBox>(&theme)) {
  probe_->setObjectName("nodeGraphNumericStyleProbe"); probe_->hide();
  probe_->setFocusPolicy(Qt::NoFocus); probe_->setCompactLayout(true);
  auxiliary_ = new QWidget(probe_.get()); auxiliary_->hide();
}
NumericFieldPainter::~NumericFieldPainter() = default;
void NumericFieldPainter::refreshTheme() { windows::refresh_themed_widget(*probe_); }
void NumericFieldPainter::paint(QPainter& painter, QRect rect, const QString& label, double value,
    double minimum, double maximum, int decimals, bool enabled, bool mixed, bool auxiliary, NumericFieldUnits units) {
  auto& field = *probe_; QSignalBlocker block(&field);
  field.setDecimals(decimals); field.setRange(minimum, maximum); field.setValue(value);
  field.setLengthUnit(units.unit, units.pixels_per_value);
  field.setEnabled(enabled); field.resize(rect.size()); field.ensurePolished();
  // Hidden probes do not receive deferred resize events. Run the real spin-box
  // layout before using its line-edit geometry and shared label/trailing metrics.
  QResizeEvent resize(field.size(), field.size()); field.resizeEvent(&resize);
  field.setFieldLabel(label);
  field.setAuxiliaryTrailingWidget(auxiliary ? auxiliary_ : nullptr);
  auto* line = static_cast<NumericLineEdit*>(field.findChild<QLineEdit*>()); line->ensurePolished();
  painter.save(); painter.translate(rect.topLeft());
  QStyleOptionSpinBox option; field.initStyleOption(&option);
  option.state &= ~(QStyle::State_HasFocus | QStyle::State_MouseOver);
  field.style()->drawComplexControl(QStyle::CC_SpinBox, &option, &painter, &field);
  const auto text_rect = line->textContentsRect().translated(line->pos());
  painter.setFont(line->font());
  painter.setPen(line->palette().color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::Text));
  const auto text = mixed ? QString::fromUtf8("—") : field.textFromValue(field.value()) + units.suffix;
  // Use the line edit's paint-device font metrics. QLineEdit aligns its rounded
  // natural text advance and retains two cursor pixels even while read-only.
  QTextLayout layout(text, line->font(), line);
  const auto metrics = line->fontMetrics();
  layout.beginLayout(); auto text_line = layout.createLine();
  text_line.setLineWidth(std::max(text_rect.width(), metrics.horizontalAdvance(text) + 1)); layout.endLayout();
  const int text_height = std::max(metrics.height(), metrics.boundingRect(text).height());
  const QPointF origin(text_rect.x() + text_rect.width() - qRound(text_line.naturalTextWidth()) - 2,
      text_rect.y() + (text_rect.height() - text_height + 1) / 2 - (text_line.ascent() - metrics.ascent()));
  painter.save(); painter.setClipRect(text_rect, Qt::IntersectClip); layout.draw(&painter, origin); painter.restore();
  paint_numeric_label(painter, field, line->geometry(), label, enabled, true);
  paint_numeric_range(painter, field, field.size(), field.rangeTrackRight(), value, minimum, maximum, enabled, mixed, false);
  painter.restore();
}
QFont numeric_label_font(QFont font) {
  if (font.pointSizeF() > 0) font.setPointSizeF(std::max(1.0, font.pointSizeF() - 1.0));
  else if (font.pixelSize() > 0) font.setPixelSize(std::max(1, font.pixelSize() - 1));
  font.setWeight(QFont::DemiBold); font.setHintingPreference(QFont::PreferFullHinting);
  font.setStyleStrategy(static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::PreferQuality));
  return font;
}
QColor numeric_disabled_color(const QWidget& widget, const QColor& dark, const QColor& canonical, float amount) {
  if (windows::effective_ui_theme(&widget) == windows::UiTheme::Dark) return dark;
  const QColor s = widget.palette().color(QPalette::Base), on = windows::theme_color(canonical, &widget);
  const auto dim = [amount](float a, float b) { return a + (b - a) * amount; };
  return QColor::fromRgbF(dim(on.redF(), s.redF()), dim(on.greenF(), s.greenF()), dim(on.blueF(), s.blueF()));
}
void paint_numeric_label(QPainter& painter, const QWidget& theme, QRect rect,
    const QString& label, bool enabled, bool compact) {
  painter.save(); painter.setRenderHint(QPainter::TextAntialiasing, true);
  painter.setFont(numeric_label_font(theme.font()));
  painter.setPen(enabled ? windows::theme_color(QColor("#858B88"), &theme) :
      numeric_disabled_color(theme, QColor("#626663"), QColor("#858B88"), .35f));
  painter.drawText(rect.adjusted(8, compact ? 0 : 6, -8, compact ? 0 : -12),
      Qt::AlignLeft | Qt::AlignVCenter, label);
  painter.restore();
}
void paint_numeric_range(QPainter& painter, const QWidget& theme, QSize size,
    int right, double value, double low, double high, bool enabled, bool mixed, bool hovered) {
  if (size.width() < 18 || size.height() < 12 || right <= 8) return;
  painter.save(); painter.setRenderHint(QPainter::Antialiasing, false);
  constexpr int left = 8;
  const int track_y = size.height() - 8;
  const QColor track = !enabled ? numeric_disabled_color(theme, QColor("#2F2B28"), QColor("#3E342D")) :
      windows::theme_color(hovered ? QColor("#754B2E") : QColor("#3E342D"), &theme);
  QPen track_pen(track, 3, Qt::SolidLine, Qt::RoundCap); track_pen.setCosmetic(true);
  painter.setPen(track_pen); painter.drawLine(left, track_y, right, track_y);
  if (!mixed && std::isfinite(low) && std::isfinite(high) && high > low) {
    const long double numerator = static_cast<long double>(value) - low;
    const long double denominator = static_cast<long double>(high) - low;
    const double fraction = std::clamp(static_cast<double>(numerator / denominator), 0.0, 1.0);
    const int handle_x = left + static_cast<int>(std::lround(fraction * (right - left)));
    if (handle_x > left) {
      const QColor fill = !enabled ? numeric_disabled_color(theme, QColor("#3B322C"), QColor("#624936")) :
          windows::theme_color(hovered ? QColor("#B36E38") : QColor("#624936"), &theme);
      QPen pen(fill, 3, Qt::SolidLine, Qt::RoundCap); pen.setCosmetic(true);
      painter.setPen(pen); painter.drawLine(left, track_y, handle_x, track_y);
    }
    const QColor handle = !enabled ? numeric_disabled_color(theme, QColor("#76583F"), QColor("#D48643")) :
        windows::theme_color(hovered ? QColor("#F09A52") : QColor("#D48643"), &theme);
    QPen pen(handle, 1); pen.setCosmetic(true); painter.setPen(pen);
    painter.drawLine(handle_x, track_y - 4, handle_x, track_y + 3);
  }
  painter.restore();
}
}
