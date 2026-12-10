#include "gradient_sampling_controls.hpp"

namespace vecto::ui::windows {

GradientSamplingControls::GradientSamplingControls(GradientRampControl* ramp, Callbacks callbacks, QWidget* parent)
  : QWidget(parent), callbacks_(std::move(callbacks)) {
  setStyleSheet(QStringLiteral(".QWidget,QLabel{background:transparent;}"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(8);
  auto* sampling = new QHBoxLayout; sampling->setSpacing(6);
  auto* spacing = new ui::ScrubbableDoubleSpinBox(this);
  spacing->setObjectName(QStringLiteral("GradientSampleSpacing"));
  spacing->setRange(1.0, 128.0); spacing->setDecimals(0);
  spacing->setValue(12.0); spacing->setDefaultValue(12.0);
  spacing->setSingleStep(1.0); spacing->setScrubStep(1.0);
  spacing->setPrefix(QStringLiteral("Every  ")); spacing->setSuffix(QStringLiteral(" px"));
  spacing->setFieldLabel(QStringLiteral("Sample spacing"));
  sampler_ = new GradientSamplerButton({
      [spacing] { return static_cast<int>(spacing->value()); },
      [this](std::vector<core::GradientSample> samples) {
        if (callbacks_.sample) callbacks_.sample(std::move(samples));
      }, {}}, this);
  sampling->addWidget(spacing, 1); sampling->addWidget(sampler_);
  layout->addLayout(sampling); layout->addWidget(ramp);
  cleanup_ = new QWidget(this);
  auto* cleanup = new QHBoxLayout(cleanup_); cleanup->setContentsMargins(0, 0, 0, 0);
  label_ = new QLabel(cleanup_);
  slider_ = new QSlider(Qt::Horizontal, cleanup_);
  slider_->setObjectName(QStringLiteral("GradientSampleCleanup"));
  slider_->setAccessibleName(QStringLiteral("Sampled gradient cleanup color count"));
  slider_->setToolTip(QStringLiteral("Reduce the sampled ramp while retaining the original colors"));
  slider_->installEventFilter(this);
  cleanup->addWidget(label_); cleanup->addWidget(slider_, 1);
  layout->addWidget(cleanup_); cleanup_->hide();
  connect(slider_, &QSlider::sliderPressed, this, [this] {
    gesture_ = callbacks_.begin && callbacks_.begin();
  });
  connect(slider_, &QSlider::valueChanged, this, [this](int value) {
    const bool discrete = !slider_->isSliderDown();
    if (discrete) gesture_ = callbacks_.begin && callbacks_.begin();
    if (gesture_ && callbacks_.cleanup && callbacks_.cleanup(static_cast<std::size_t>(value)))
      count_ = value;
    const QSignalBlocker blocker(slider_);
    slider_->setValue(count_);
    if (discrete) finish();
  });
  connect(slider_, &QSlider::sliderReleased, this, [this] { finish(); });
}

void GradientSamplingControls::setEntry(const core::AppearanceEntry* entry, bool path, bool eligible) {
  const auto incoming = entry ? std::optional<core::AppearanceEntry>{*entry} : std::nullopt;
  if (entry_ != incoming) sampler_->cancelSampling();
  entry_ = incoming;
  const auto* sampling = !entry ? nullptr : path
      ? (entry->path_length_material && entry->path_length_material->sampling
          ? &*entry->path_length_material->sampling : nullptr)
      : (entry->material.sampling ? &*entry->material.sampling : nullptr);
  setSampling(sampling, eligible);
}

void GradientSamplingControls::setEffect(const core::EffectEntry* effect, bool eligible) {
  const auto incoming = effect ? std::optional<core::EffectEntry>{*effect} : std::nullopt;
  if (effect_ != incoming) sampler_->cancelSampling();
  effect_ = incoming;
  setSampling(effect && effect->ramp_sampling ? &*effect->ramp_sampling : nullptr, eligible);
}

void GradientSamplingControls::setSampling(const core::SampledGradientIntent* sampling, bool eligible) {
  setEnabled(eligible);
  cleanup_->setVisible(sampling != nullptr);
  if (!sampling) return;
  count_ = sampling->color_count;
  const QSignalBlocker blocker(slider_);
  slider_->setRange(2, static_cast<int>(std::min<std::size_t>(256U, sampling->raw_stops.size())));
  slider_->setValue(count_);
  label_->setText(QStringLiteral("Cleanup  %1 of %2 colors").arg(count_).arg(sampling->raw_stops.size()));
}

bool GradientSamplingControls::eventFilter(QObject* watched, QEvent* event) {
  if (watched == slider_ && gesture_ && event->type() == QEvent::KeyPress &&
      static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    gesture_ = false;
    { const QSignalBlocker blocker(slider_); slider_->setSliderDown(false); }
    if (callbacks_.cancel) callbacks_.cancel();
    return true;
  }
  return QWidget::eventFilter(watched, event);
}

void GradientSamplingControls::finish() {
  if (!std::exchange(gesture_, false)) return;
  if (callbacks_.finish) callbacks_.finish();
}

}  // namespace vecto::ui::windows
