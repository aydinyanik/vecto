#include "color_preview_control.hpp"
#include "hdr_peak_overrides.hpp"

namespace vecto::ui::windows {

ColorPreviewControl::ColorPreviewControl(double initial, std::function<void(double)> preview,
                     HdrPreviewBinding hdr, QWidget* parent)
  : QWidget(parent), accepted_(initial), preview_(std::move(preview)), hdr_(std::move(hdr)) {
  // Styled by the application sheet: a local copy would restyle it when the menu action adopts it.
  setObjectName(QStringLiteral("ColorPreviewControl"));
  auto* layout = new QVBoxLayout(this);
  auto* output_row = new QHBoxLayout;
  auto* output_label = new QLabel(QStringLiteral("Display output"), this);
  output_ = new QComboBox(this);
  output_->setObjectName(QStringLiteral("PreviewDisplayOutput"));
  output_->setAccessibleName(QStringLiteral("Preview display output"));
  output_->setToolTip(QStringLiteral("Auto shows HDR highlights on HDR displays; SDR always previews sRGB"));
  output_->addItem(QStringLiteral("Auto"), int(renderer::HdrPreference::automatic));
  output_->addItem(QStringLiteral("SDR"), int(renderer::HdrPreference::sdr));
  output_->setCurrentIndex(output_->findData(int(hdr_.initial)));
  output_label->setBuddy(output_);
  connect(output_, &QComboBox::currentIndexChanged, this, [this] {
    if (hdr_.set) hdr_.set(renderer::HdrPreference(output_->currentData().toInt()));
    sync_peak();
  });
  output_row->addWidget(output_label); output_row->addWidget(output_, 1);
  layout->addLayout(output_row);
  view_ = new QLabel(this);
  view_->setObjectName(QStringLiteral("PreviewDisplayStatus"));
  view_->setWordWrap(true);
  layout->addWidget(view_);
  auto* peak_row = new QHBoxLayout;
  auto* peak_field = make_numeric_field(QStringLiteral("Peak"), 0.0, {.object_name=QStringLiteral("PreviewHdrPeak"),
      .accessible_name=QStringLiteral("HDR peak brightness for this monitor in candelas per square metre"),
      .minimum=80, .maximum=maximum_hdr_peak_nits, .decimals=1, .step=10, .scrub=1, .keyboard_tracking=false,
      .suffix=QStringLiteral(" cd/m²")}, this);
  peak_ = peak_field->editor();
  peak_->setToolTip(QStringLiteral(
      "Highlight peak for this monitor, overriding what the display reports. Applies only to this monitor "
      "and only while it shows HDR; Reset returns to the reported peak"));
  connect(peak_, &QDoubleSpinBox::valueChanged, this, [this](double value) { set_peak(value); });
  connect(peak_, &QDoubleSpinBox::editingFinished, this, [this] {
    if (peak_->isEnabled()) accepted_peak_ = peak_->value();
  });
  peak_->setStepFinishedCallback([this] { if (peak_->isEnabled()) accepted_peak_ = peak_->value(); });
  peak_->setEditingCanceledCallback([this] { set_peak(accepted_peak_); sync_peak(); });
  peak_->setResetCallback([this] { accepted_peak_.reset(); set_peak(std::nullopt); sync_peak(); });
  peak_row->addWidget(peak_field);
  reset_peak_ = new QPushButton(QStringLiteral("Reset"), this);
  reset_peak_->setObjectName(QStringLiteral("ResetPreviewHdrPeak"));
  reset_peak_->setAccessibleName(QStringLiteral("Reset HDR peak to the reported value"));
  connect(reset_peak_, &QPushButton::clicked, this, [this] { accepted_peak_.reset(); set_peak(std::nullopt); sync_peak(); });
  peak_row->addWidget(reset_peak_);
  layout->addLayout(peak_row);
  sync_peak();
  auto* row = new QHBoxLayout;
  auto* field = make_numeric_field(QStringLiteral("Exposure"), 0.0, {.object_name=QStringLiteral("PreviewExposure"),
      .accessible_name=QStringLiteral("Preview exposure in stops"), .minimum=-20, .maximum=20, .decimals=2,
      .step=.25, .scrub=.05}, this);
  exposure_ = field->editor();
  exposure_->setToolTip(QStringLiteral("Preview brightness in stops; does not change document colors"));
  exposure_->setDefaultValue(0);
  exposure_->setValue(initial);
  connect(exposure_, &QDoubleSpinBox::valueChanged, this, [this](double value) { preview_(value); });
  connect(exposure_, &QDoubleSpinBox::editingFinished, this, [this] { accepted_ = exposure_->value(); });
  exposure_->setEditingCanceledCallback([this] { exposure_->setValue(accepted_); });
  row->addWidget(field);
  auto* reset = new QPushButton(QStringLiteral("Reset"), this);
  reset->setObjectName(QStringLiteral("ResetPreviewExposure"));
  connect(reset, &QPushButton::clicked, this, [this] { exposure_->setValue(0); accepted_ = 0; });
  row->addWidget(reset); layout->addLayout(row);
  setMinimumWidth(280);
}

void ColorPreviewControl::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  sync_peak();  // The window may have moved to another display since.
}

void ColorPreviewControl::refresh_status() {
  const auto status = hdr_.status ? hdr_.status() : renderer::HdrOutputStatus{false, "sRGB SDR preview", 0, 0};
  const auto text = QString::fromStdString(status.detail);
  view_->setText(text);
  view_->setAccessibleName(QStringLiteral("Preview view: ") + text);
}

// Shows the current monitor's peak: its override, else the reported value.
void ColorPreviewControl::sync_peak() {
  const auto status = hdr_.status ? hdr_.status() : renderer::HdrOutputStatus{};
  const bool editable = hdr_.set_peak && status.hdr_transport;
  accepted_peak_ = status.peak_override ? std::optional<double>(status.peak_nits) : std::nullopt;
  {
    const QSignalBlocker blocker(peak_);
    peak_->setValue(status.peak_nits > 0 ? status.peak_nits : peak_->minimum());
    peak_->setDefaultValue(status.detected_peak_nits > 0 ? status.detected_peak_nits : peak_->minimum());
  }
  peak_->setEnabled(editable);
  reset_peak_->setEnabled(editable && status.peak_override);
  refresh_status();
}

void ColorPreviewControl::set_peak(std::optional<double> nits) {
  if (!peak_->isEnabled() || !hdr_.set_peak) return;
  (void)hdr_.set_peak(nits);
  reset_peak_->setEnabled(nits.has_value());
  refresh_status();
}

}  // namespace vecto::ui::windows
