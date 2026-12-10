#include "color_picker_widgets.hpp"
#include "ui_theme.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include <algorithm>

// Named-ink paint in the shared color picker (docs/features/pdf-export.md 4.2):
// an ink-bound use edits its own tint; its alternate belongs to the Spot swatch.
namespace vecto::ui::windows {

void ColorPickerPopover::setup_ink_row(QVBoxLayout& root) {
  ink_row_ = new QWidget(this);
  ink_row_->setObjectName(QStringLiteral("ColorPickerInk"));
  auto* row = new QHBoxLayout(ink_row_);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(7);
  ink_name_ = new QLabel(ink_row_);
  ink_name_->setObjectName(QStringLiteral("ColorPickerInkName"));
  ink_name_->setToolTip(QStringLiteral("Named ink (Spot swatch). Edit its alternate color on the Spot swatch; "
                                       "CMYK PDF export prints it on its own plate."));
  row->addWidget(ink_name_, 1);
  ink_tint_ = new CompactScrubbableSpinBox(ink_row_);
  ink_tint_->setObjectName(QStringLiteral("ColorPickerInkTint"));
  ink_tint_->setFieldLabel(QStringLiteral("Tint"));
  ink_tint_->setAccessibleName(QStringLiteral("Ink tint"));
  ink_tint_->setRange(0, 100);
  ink_tint_->setDecimals(1);
  ink_tint_->setSingleStep(1);
  ink_tint_->setScrubStep(1);
  ink_tint_->setAbsoluteRangeScrub(true);
  ink_tint_->setSuffix(QStringLiteral(" %"));
  ink_tint_->setDefaultValue(100);
  ink_tint_->setToolTip(QStringLiteral("Tint of this use of the ink; 0% is distinct from zero opacity."));
  ink_tint_->setEditingCanceledCallback([this] { cancel_explicit_edit(); });
  row->addWidget(ink_tint_, 1);
  ink_process_ = new QToolButton(ink_row_);
  ink_process_->setObjectName(QStringLiteral("ColorPickerInkToProcess"));
  ink_process_->setText(QStringLiteral("Convert to Process"));
  ink_process_->setToolTip(QStringLiteral("Convert only this use to process color (its alternate at this tint). "
                                          "Other uses keep the ink."));
  row->addWidget(ink_process_);
  root.addWidget(ink_row_);
  connect(ink_tint_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (refreshing_ || !core::color_space_ink(color_.space)) return;
    apply_color(core::ink_color(color_.ink, std::clamp(value / 100.0, 0.0, 1.0), color_.alpha));
  });
  connect(ink_process_, &QToolButton::clicked, this, [this] {
    if (!core::color_space_ink(color_.space)) return;
    // The alternate's own encoding at this tint: CMYK keeps ink numbers.
    apply_color(core::color_math::ink_appearance(color_));
  });
  ink_row_->setVisible(false);
}

void ColorPickerPopover::refresh_ink_row() {
  if (!ink_row_) return;
  const bool ink = core::color_space_ink(color_.space);
  ink_row_->setVisible(ink);
  if (!ink) return;
  QString name = QStringLiteral("Missing ink");
  if (swatch_hooks_.swatches)
    for (const auto& swatch : swatch_hooks_.swatches())
      if (swatch.id == QString::fromStdString(color_.ink.text())) name = swatch.name;
  ink_name_->setText(QStringLiteral("Ink · %1").arg(name));
  const bool was = refreshing_;
  refreshing_ = true;
  ink_tint_->setValue(color_.red * 100.0);
  refreshing_ = was;
}

}  // namespace vecto::ui::windows
