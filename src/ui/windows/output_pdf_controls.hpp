#pragma once
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/output_intent.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QVBoxLayout>
#include <functional>
#include <utility>

namespace vecto::ui::windows {
// PDF delivery policy of the render configuration (docs/features/pdf-export.md
// section 5). Output-preset state: Apply/Revert, history and named presets
// carry it with the rest of the preset; none of it is animated artwork.
class OutputPdfControls final {
 public:
  OutputPdfControls(QWidget* parent, QVBoxLayout* rows, std::function<void(const core::PdfSettings&)> changed,
                    std::function<void()> committed, std::function<void()> cancelled)
      : changed_(std::move(changed)), committed_(std::move(committed)) {
    pane_ = new QWidget(parent);
    pane_->setObjectName("OutputPdfSettings");
    auto* fields = new QFormLayout(pane_);
    fields->setContentsMargins(0, 0, 0, 0);
    fields->setSpacing(6);
    rows->addWidget(pane_);
    color_ = combo("OutputPdfColor", "PDF color mode",
        {"RGB · ICC characterized", "CMYK · Preserve inks and overprint", "CMYK · Spots to process"},
        "RGB converts every paint to ICC RGB. CMYK keeps authored CMYK numbers, pure K, named inks and "
        "overprint, converts RGB paint into the CMYK output condition and prints no artboard background.");
    fields->addRow(QStringLiteral("Color"), color_);
    standard_ = combo("OutputPdfStandard", "PDF standard", {"None", "PDF/X-4"},
        "PDF/X-4 embeds the CMYK output condition, identifies the file and enforces its color rules. "
        "Final conformance needs an independent preflight of the exported file.");
    fields->addRow(QStringLiteral("Standard"), standard_);
    pages_ = combo("OutputPdfPages", "PDF page layout", {"One document", "One file per artboard"},
        "One document places the queued artboards as ordered pages of a single PDF.");
    fields->addRow(QStringLiteral("Pages"), pages_);
    allow_ = new QCheckBox(QStringLiteral("Allow process conversion"), pane_);
    allow_->setObjectName("OutputPdfAllowProcess");
    allow_->setToolTip(QStringLiteral("Lets rasterized effects and procedural paints turn named inks and "
        "preserved CMYK into process color. Off: such scopes block the export."));
    bind_check_default(allow_, false);
    fields->addRow(allow_);
    raster_ppi_ = field("OutputPdfRasterPpi", "Raster resolution", "PDF raster fallback resolution", 36, 2400, 300,
        " ppi", "Resolution of rasterized effects and paints on the page. Vector paths stay vector.");
    fields->addRow(raster_ppi_);
    max_image_ppi_ = field("OutputPdfMaxImagePpi", "Image limit", "PDF maximum image resolution", 0, 4800, 0,
        " ppi", "0 keeps source pixels. Images above the limit are reported in preflight.");
    fields->addRow(max_image_ppi_);
    minimum_stroke_ = field("OutputPdfMinimumStroke", "Minimum stroke", "PDF minimum stroke width", 0, 10, .25,
        " pt", "Preflight reports evaluated strokes thinner than this on the page.");
    minimum_stroke_->setDecimals(2);
    fields->addRow(minimum_stroke_);
    const auto combo_changed = [this](QComboBox* box, auto apply) {
      QObject::connect(box, qOverload<int>(&QComboBox::currentIndexChanged), pane_, [this, apply](int row) {
        if (row < 0) return;
        apply(row);
        // PDF/X-4 here declares a CMYK output condition.
        if (value_.standard == core::PdfStandard::pdf_x4 && value_.color == core::PdfColorMode::rgb)
          value_.color = core::PdfColorMode::cmyk;
        changed_(value_); committed_();
      });
    };
    combo_changed(color_, [this](int row) {
      value_.color = static_cast<core::PdfColorMode>(row);
      if (value_.color == core::PdfColorMode::rgb) value_.standard = core::PdfStandard::none;
    });
    combo_changed(standard_, [this](int row) { value_.standard = static_cast<core::PdfStandard>(row); });
    combo_changed(pages_, [this](int row) { value_.pages = static_cast<core::PdfPageLayout>(row); });
    QObject::connect(allow_, &QCheckBox::clicked, pane_, [this](bool checked) {
      value_.allow_process_conversion = checked; changed_(value_); committed_();
    });
    numeric(raster_ppi_, &core::PdfSettings::raster_ppi, cancelled);
    numeric(max_image_ppi_, &core::PdfSettings::max_image_ppi, cancelled);
    numeric(minimum_stroke_, &core::PdfSettings::minimum_stroke_pt, std::move(cancelled));
    set_value({});
  }
  void set_value(const core::RasterExportPreset& preset) {
    value_ = preset.pdf;
    const QSignalBlocker a(color_), b(standard_), c(pages_), d(allow_), e(raster_ppi_), f(max_image_ppi_), g(minimum_stroke_);
    color_->setCurrentIndex(static_cast<int>(value_.color));
    standard_->setCurrentIndex(static_cast<int>(value_.standard));
    pages_->setCurrentIndex(static_cast<int>(value_.pages));
    allow_->setChecked(value_.allow_process_conversion);
    allow_->setEnabled(enabled_ && core::pdf_print_policy(value_));
    raster_ppi_->setValue(value_.raster_ppi);
    max_image_ppi_->setValue(value_.max_image_ppi);
    minimum_stroke_->setValue(value_.minimum_stroke_pt);
    pane_->setVisible(preset.format == core::OutputFormat::pdf);
  }
  void setEnabled(bool enabled) {
    enabled_ = enabled;
    for (QWidget* w : {static_cast<QWidget*>(color_), static_cast<QWidget*>(standard_), static_cast<QWidget*>(pages_),
                       static_cast<QWidget*>(raster_ppi_), static_cast<QWidget*>(max_image_ppi_),
                       static_cast<QWidget*>(minimum_stroke_)}) w->setEnabled(enabled);
    allow_->setEnabled(enabled && core::pdf_print_policy(value_));
  }

 private:
  QComboBox* combo(const char* name, const char* accessible, std::initializer_list<const char*> items,
                   const char* tip) {
    auto* box = new QComboBox(pane_);
    box->setObjectName(QString::fromLatin1(name));
    box->setAccessibleName(QString::fromLatin1(accessible));
    for (const char* item : items) box->addItem(QString::fromUtf8(item));
    box->setToolTip(QString::fromUtf8(tip));
    bind_combo_default(box, 0);
    return box;
  }
  ScrubbableDoubleSpinBox* field(const char* name, const char* label, const char* accessible, double low, double high,
                                 double fallback, const char* suffix, const char* tip) {
    auto* f = new ScrubbableDoubleSpinBox(pane_);
    f->setObjectName(QString::fromLatin1(name));
    f->setFieldLabel(QString::fromUtf8(label));
    f->setAccessibleName(QString::fromUtf8(accessible));
    f->setRange(low, high);
    f->setDecimals(2);
    f->setSingleStep(1);
    f->setScrubStep(1);
    f->setScrubModifierSteps(.1, 10);
    f->setSuffix(QString::fromUtf8(suffix));
    f->setDefaultValue(fallback);
    f->setValue(fallback);
    f->setToolTip(QString::fromUtf8(tip));
    return f;
  }
  void numeric(ScrubbableDoubleSpinBox* f, double core::PdfSettings::* member, std::function<void()> cancelled) {
    QObject::connect(f, qOverload<double>(&QDoubleSpinBox::valueChanged), pane_, [this, member](double value) {
      // An image limit is either off (0) or a usable resolution.
      if (member == &core::PdfSettings::max_image_ppi && value > 0 && value < 36) value = 36;
      value_.*member = value; changed_(value_);
    });
    QObject::connect(f, &QDoubleSpinBox::editingFinished, pane_, [this] { committed_(); });
    f->setEditingCanceledCallback(std::move(cancelled));
  }

  QWidget* pane_{};
  QComboBox *color_{}, *standard_{}, *pages_{};
  QCheckBox* allow_{};
  ScrubbableDoubleSpinBox *raster_ppi_{}, *max_image_ppi_{}, *minimum_stroke_{};
  core::PdfSettings value_;
  bool enabled_{true};
  std::function<void(const core::PdfSettings&)> changed_;
  std::function<void()> committed_;
};
}  // namespace vecto::ui::windows
