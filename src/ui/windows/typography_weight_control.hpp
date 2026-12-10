#pragma once
#include "../numeric_field.hpp"
#include "typography_font_options.hpp"
#include "ui_icons.hpp"
#include <QtWidgets/QToolButton>

namespace vecto::ui::windows {
class TypographyWeightControl final : public ui::ScrubbableDoubleSpinBox {
 public:
  explicit TypographyWeightControl(QWidget* parent);
  void setFontOptions(TypographyFontOptions options);
  [[nodiscard]] double authoredValue(double value) const;
  [[nodiscard]] const TypographyFontOptions& fontOptions() const;
  bool preview_open() const;
  void dismiss();
 protected:
  QString textFromValue(double value) const override;
  QValidator::State validate(QString& text, int& position) const override;
  double valueFromText(const QString& text) const override;
  void typingPresentationChanged() override;
  void resizeEvent(QResizeEvent* event) override;
  [[nodiscard]] int rangeTrackRight() const override;
  void stepBy(int steps) override;
 private:
  void showWeights();
  TypographyFontOptions options_;
  QToolButton* arrow_{};
  QPointer<QMenu> menu_;
};
} // namespace vecto::ui::windows
