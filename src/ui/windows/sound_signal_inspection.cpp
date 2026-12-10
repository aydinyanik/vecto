#include "sound_signal_inspection.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

SoundSignalCurve::SoundSignalCurve(QWidget* parent)
  : QWidget(parent) {
  setObjectName("SoundSignalCurve"); setAccessibleName("Sound output signal preview"); setMinimumHeight(110);
}

void SoundSignalCurve::paintEvent(QPaintEvent*) {
  QPainter painter(this); painter.fillRect(rect(), palette().base());
  const auto plot = QRectF(rect()).adjusted(8, 8, -8, -25);
  painter.setPen(palette().mid().color()); painter.drawRect(plot);
  if (!count) { painter.setPen(palette().text().color()); painter.drawText(plot, Qt::AlignCenter, "Refresh to sample the Sound signal"); return; }
  QPainterPath path;
  for (std::size_t i = 0; i < count; ++i) {
    const QPointF point(plot.left() + double(i) / (resolution - 1) * plot.width(), plot.bottom() - std::clamp(values[i], 0.0, 1.0) * plot.height());
    if (!i) path.moveTo(point); else path.lineTo(point);
  }
  painter.setRenderHint(QPainter::Antialiasing); painter.setPen(QPen(palette().highlight().color(), 1.5)); painter.drawPath(path);
  painter.setPen(palette().text().color());
  painter.drawText(QRectF(8, height() - 22, width() - 16, 18), Qt::AlignLeft, QString::number(start, 'f', 2) + " s");
  painter.drawText(QRectF(8, height() - 22, width() - 16, 18), Qt::AlignRight, QString::number(end, 'f', 2) + " s");
}

SoundSignalInspection::SoundSignalInspection(core::EditorServices& editor, QWidget* parent)
  : QWidget(parent), editor_(editor) {
  setObjectName("SoundSignalInspection");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  features_ = new QLabel; features_->setObjectName("SoundTonalReadout"); features_->setWordWrap(true); layout->addWidget(features_);
  auto* form = form_ = new QFormLayout; layout->addLayout(form);
  band_ = new QComboBox; band_->setObjectName("SoundInspectBand");
  for (int i = 1; i <= 4; ++i) band_->addItem(QStringLiteral("Band %1").arg(i));
  form->addRow("Source", band_);
  channel_ = new QComboBox; channel_->setObjectName("SoundInspectOutput");
  for (const auto* name : {"Position X", "Position Y", "Rotation", "Scale X", "Scale Y", "Density", "Source", "Opacity", "Hue", "Saturation", "Lightness", "Value"}) channel_->addItem(name);
  form->addRow("Output", channel_);
  const auto number = [&](QString label, QString name, double value, double minimum, double maximum, int decimals) {
    auto* field = make_numeric_field(label, value, {.minimum=minimum, .maximum=maximum, .decimals=decimals, .step=1}, nullptr);
    field->setObjectName(name);
    auto* spin = field->editor(); spin->setValue(value);
    connect(spin, &QDoubleSpinBox::valueChanged, this, [this] { stale(); }); form->addRow(field); return spin;
  };
  members_ = number("Member Count", "SoundInspectMembers", 16, 1, 1'000'000, 0);
  member_ = number("Member Index", "SoundInspectMember", 0, 0, 999'999, 0);
  span_ = number("Time Span (s)", "SoundInspectSpan", 4, .1, 120, 2);
  auto* refresh = new QPushButton("Refresh Signal Preview"); refresh->setObjectName("SoundInspectRefresh"); layout->addWidget(refresh);
  status_ = new QLabel("Preview uses current-frame settings, before assignment strength and Fields."); status_->setObjectName("SoundInspectStatus"); status_->setWordWrap(true); layout->addWidget(status_);
  curve_ = new SoundSignalCurve; layout->addWidget(curve_);
  connect(refresh, &QPushButton::clicked, this, [this] { begin(); });
  connect(channel_, &QComboBox::currentIndexChanged, this, [this] { stale(); });
  connect(band_, &QComboBox::currentIndexChanged, this, [this] { readout(); });
  connect(&timer_, &QTimer::timeout, this, [this] { sample(); });
}

void SoundSignalInspection::refresh(const core::SoundObjectIntent* effector, std::shared_ptr<const core::SoundAudioData> data, double seconds) {
  const std::optional<core::Uuid> owner = effector ? std::optional{effector->id} : std::nullopt;
  const auto revision = editor_.session.document().mutation_revision();
  if (owner != owner_ || revision != revision_ || seconds != seconds_ || data != data_) stale();
  owner_ = owner; revision_ = revision; seconds_ = seconds; data_ = std::move(data); readout();
  scalar_ = owner && editor_.session.displayed_document().find_field(*owner);
  form_->setRowVisible(channel_, !scalar_);
  members_->parentWidget()->setVisible(!scalar_);
  member_->parentWidget()->setVisible(!scalar_);
}

void SoundSignalInspection::stale() {
  timer_.stop(); pending_.reset(); pending_data_.reset();
  if (status_) status_->setText("Preview out of date. Refresh samples current-frame settings before assignment strength and Fields.");
}

void SoundSignalInspection::readout() {
  const auto* effector = owner_ ? editor_.session.displayed_document().find_sound(*owner_) : nullptr;
  const auto time = data_ && effector ? core::sound_audio_time(*data_, effector->sound_audio, seconds_) : std::nullopt;
  if (!time) { features_->setText("No audio at this time. Manual rhythm can still be inspected."); return; }
  const auto& band = core::sound_audio_band(effector->sound_audio, static_cast<std::size_t>(band_->currentIndex()));
  const auto value = core::sound_band_features(*data_, band, core::sound_spectrum_at(*data_, *time, band.channel));
  features_->setText(QStringLiteral("Raw band: %1 Hz · confidence %2%\nBrightness %3 · tonal %4 · RMS %5")
      .arg(value.pitch_hz, 0, 'f', 1).arg(value.confidence * 100, 0, 'f', 0)
      .arg(value.brightness, 0, 'f', 3).arg(value.tonality, 0, 'f', 3).arg(value.rms, 0, 'f', 3));
}

void SoundSignalInspection::begin() {
  const auto* effector = owner_ ? editor_.session.displayed_document().find_sound(*owner_) : nullptr;
  if (!effector) return;
  pending_ = *effector; pending_data_ = data_;
  pending_members_ = static_cast<std::size_t>(members_->value());
  pending_member_ = static_cast<std::uint32_t>(std::min(member_->value(), double(pending_members_ - 1)));
  pending_channel_ = scalar_ ? 11 : static_cast<std::size_t>(channel_->currentIndex());
  curve_->start = seconds_ - span_->value() * .25; curve_->end = curve_->start + span_->value(); curve_->count = 0;
  status_->setText("Sampling current-frame settings…"); curve_->update(); timer_.start(0);
}

void SoundSignalInspection::sample() {
  if (!pending_) { timer_.stop(); return; }
  const auto i = curve_->count;
  const auto seconds = std::lerp(curve_->start, curve_->end, double(i) / (SoundSignalCurve::resolution - 1));
  curve_->values[i] = core::sample_sound_signal(*pending_, pending_data_, seconds, pending_member_, pending_members_, scalar_)[pending_channel_];
  ++curve_->count; curve_->update();
  if (curve_->count == SoundSignalCurve::resolution) {
    timer_.stop(); pending_.reset(); pending_data_.reset();
    status_->setText("Current-frame settings · normalized Sound influence · before assignment strength and Fields");
  }
}

}  // namespace vecto::ui::windows
