#include "output_pixel_art_controls.hpp"

#include "attribute_help.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

#include <cmath>
#include <utility>

namespace vecto::ui::windows {
namespace {
// Shown before each field's own description while the format is SVG or PDF.
const auto kVectorFormatHelp = QStringLiteral("OutputPixelArtVectorFormat");
// Shown before the sprite-sheet fields while the format is not PNG.
const auto kSpriteFormatHelp = QStringLiteral("OutputSpriteSheetPngOnly");

std::uint32_t whole(const ui::ScrubbableDoubleSpinBox* field) {
  return static_cast<std::uint32_t>(std::lround(field->value()));
}
}  // namespace

OutputPixelArtControls::OutputPixelArtControls(QWidget* parent, QVBoxLayout* rows, Changed changed,
                                               std::function<void()> committed,
                                               std::function<void()> cancelled)
    : changed_(std::move(changed)), committed_(std::move(committed)) {
  pane_ = new QWidget(parent);
  pane_->setObjectName(QStringLiteral("OutputPixelArtSettings"));
  auto* fields = new QFormLayout(pane_);
  fields->setContentsMargins(0, 0, 0, 0);
  fields->setSpacing(6);
  rows->addWidget(pane_);

  snap_ = new QComboBox(pane_);
  snap_->setObjectName(QStringLiteral("OutputPixelSnap"));
  snap_->setAccessibleName(QStringLiteral("Pixel snap"));
  snap_->addItems({QStringLiteral("Off"), QStringLiteral("Groups"), QStringLiteral("Objects")});
  bind_combo_default(snap_, 0);
  bind_attribute_help(snap_);
  fields->addRow(QStringLiteral("Pixel snap"), snap_);

  antialiasing_ = new QCheckBox(QStringLiteral("Anti-aliasing"), pane_);
  antialiasing_->setObjectName(QStringLiteral("OutputAntialiasing"));
  antialiasing_->setAccessibleName(QStringLiteral("Anti-aliasing"));
  bind_check_default(antialiasing_, true);
  bind_attribute_help(antialiasing_);
  fields->addRow(antialiasing_);

  upscale_ = whole_field("OutputUpscale", QStringLiteral("Upscale"), core::kMaximumOutputUpscale, QStringLiteral(" ×"));
  upscale_->setMinimum(1);
  upscale_->setDefaultValue(1);
  upscale_->setValue(1);
  fields->addRow(upscale_);

  delivered_ = new QLabel(pane_);
  delivered_->setObjectName(QStringLiteral("OutputUpscaleDelivered"));
  delivered_->setVisible(false);
  fields->addRow(delivered_);

  sprite_sheet_ = new QCheckBox(QStringLiteral("Sprite sheet"), pane_);
  sprite_sheet_->setObjectName(QStringLiteral("OutputSpriteSheet"));
  sprite_sheet_->setAccessibleName(QStringLiteral("Sprite sheet"));
  bind_check_default(sprite_sheet_, false);
  bind_attribute_help(sprite_sheet_);
  fields->addRow(sprite_sheet_);

  sprite_columns_ = whole_field("OutputSpriteColumns", QStringLiteral("Columns"), core::kMaximumSpriteColumns, {});
  // 0 picks the smallest square grid that holds every frame.
  sprite_columns_->setSpecialValueText(QStringLiteral("Auto"));
  fields->addRow(sprite_columns_);
  sprite_padding_ = whole_field("OutputSpritePadding", QStringLiteral("Padding"), core::kMaximumSpritePadding,
                                QStringLiteral(" px"));
  fields->addRow(sprite_padding_);

  QObject::connect(snap_, qOverload<int>(&QComboBox::currentIndexChanged), pane_, [this](int row) {
    if (row < 0) return;
    emit_changed();
    committed_();
  });
  for (auto* box : {antialiasing_, sprite_sheet_}) {
    QObject::connect(box, &QCheckBox::clicked, pane_, [this] {
      emit_changed();
      committed_();
    });
  }
  for (auto* field : {upscale_, sprite_columns_, sprite_padding_}) {
    QObject::connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), pane_, [this] { emit_changed(); });
    QObject::connect(field, &QDoubleSpinBox::editingFinished, pane_, [this] { committed_(); });
    field->setEditingCanceledCallback(cancelled);
  }
}

ui::ScrubbableDoubleSpinBox* OutputPixelArtControls::whole_field(const char* name, const QString& label,
                                                                 double maximum, const QString& suffix) {
  auto* field = new ui::ScrubbableDoubleSpinBox(pane_);
  field->setObjectName(QString::fromLatin1(name));
  field->setFieldLabel(label);
  field->setAccessibleName(label);
  field->setRange(0, maximum);
  field->setDecimals(0);
  field->QDoubleSpinBox::setDecimals(0);
  field->setSingleStep(1);
  field->setScrubStep(1);
  field->setScrubModifierSteps(1, 4);
  field->setSuffix(suffix);
  field->setDefaultValue(0);
  field->setValue(0);
  bind_attribute_help(field);
  return field;
}

void OutputPixelArtControls::set_value(const core::RasterExportPreset& preset, std::uint32_t rendered_width,
                                       std::uint32_t rendered_height) {
  value_ = preset;
  const QSignalBlocker a(snap_), b(antialiasing_), c(upscale_), d(sprite_sheet_), e(sprite_columns_),
      f(sprite_padding_);
  snap_->setCurrentIndex(static_cast<int>(preset.pixel_snap));
  antialiasing_->setChecked(preset.antialiasing);
  upscale_->setValue(preset.upscale);
  sprite_sheet_->setChecked(preset.sprite_sheet);
  sprite_columns_->setValue(preset.sprite_columns);
  sprite_padding_->setValue(preset.sprite_padding);
  const bool raster = core::raster_pixel_output(preset.format);
  const bool enlarged = raster && preset.upscale > 1 && rendered_width && rendered_height;
  delivered_->setVisible(enlarged);
  if (enlarged) {
    delivered_->setText(QStringLiteral("%1 × %2 → %3 × %4 px")
                            .arg(rendered_width)
                            .arg(rendered_height)
                            .arg(rendered_width * preset.upscale)
                            .arg(rendered_height * preset.upscale));
  }
  refresh_enabled();
}

void OutputPixelArtControls::setEnabled(bool enabled) {
  enabled_ = enabled;
  refresh_enabled();
}

void OutputPixelArtControls::refresh_enabled() {
  const bool raster = core::raster_pixel_output(value_.format);
  for (QWidget* widget : {static_cast<QWidget*>(snap_), static_cast<QWidget*>(antialiasing_),
                          static_cast<QWidget*>(upscale_)}) {
    widget->setEnabled(enabled_ && raster);
    // Disabled for vector formats: say why before the field's own description.
    widget->setProperty(attribute_help_override_key, raster ? QString{} : kVectorFormatHelp);
  }
  const bool png = value_.format == core::OutputFormat::png;
  sprite_sheet_->setEnabled(enabled_ && png);
  sprite_sheet_->setProperty(attribute_help_override_key, png ? QString{} : kSpriteFormatHelp);
  for (QWidget* widget : {static_cast<QWidget*>(sprite_columns_), static_cast<QWidget*>(sprite_padding_)}) {
    widget->setEnabled(enabled_ && png && value_.sprite_sheet);
    widget->setProperty(attribute_help_override_key, png ? QString{} : kSpriteFormatHelp);
  }
}

void OutputPixelArtControls::emit_changed() {
  const auto row = snap_->currentIndex();
  value_.pixel_snap = row == 1 ? core::PixelSnap::groups : row == 2 ? core::PixelSnap::objects : core::PixelSnap::off;
  value_.antialiasing = antialiasing_->isChecked();
  value_.upscale = whole(upscale_);
  value_.sprite_sheet = sprite_sheet_->isChecked();
  value_.sprite_columns = whole(sprite_columns_);
  value_.sprite_padding = whole(sprite_padding_);
  refresh_enabled();
  changed_(value_);
}

}  // namespace vecto::ui::windows
