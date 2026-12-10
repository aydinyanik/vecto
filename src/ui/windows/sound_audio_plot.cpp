#include "sound_audio_plot.hpp"

namespace vecto::ui::windows {

SoundAudioPlot::SoundAudioPlot(QWidget* parent)
  : QWidget(parent) {
  setObjectName("SoundAudioPlot"); setMinimumHeight(170); setMinimumWidth(120);
  setAccessibleName("Sound waveform and frequency spectrum");
  setToolTip("Waveform: source amplitude over time. Combined spectrum: 128 logarithmic cells from a 4096-sample Hann FFT. Colored strips show enabled bands 1–4 (respecting Solo); narrow bands are approximate.");
}

void SoundAudioPlot::refresh(std::shared_ptr<const core::SoundAudioData> data, core::SoundAudioIntent intent, double seconds,
             std::optional<core::SoundRhythmIntent> rhythm, std::span<const core::SoundBeatMarker> markers) {
  if (!std::ranges::equal(markers_, markers)) markers_.assign(markers.begin(), markers.end());
  data_ = std::move(data); intent_ = std::move(intent); seconds_ = seconds; rhythm_ = rhythm; update();
}

void SoundAudioPlot::setMarkerEditing(std::function<void(std::size_t)> selected, std::function<void(double)> moved, std::function<void(bool)> finished) {
  selected_ = std::move(selected); moved_ = std::move(moved); finished_ = std::move(finished); setFocusPolicy(Qt::StrongFocus);
}

void SoundAudioPlot::setMarkerSelection(std::size_t index) { marker_ = index; update(); }

void SoundAudioPlot::setBeatView(std::function<void(double)> downbeat) {
  spectrum_ = false; downbeat_ = std::move(downbeat); setFixedHeight(90);
  setAccessibleName("Sound waveform and authored beat grid");
  setToolTip("Solid lines are beats; stronger lines start bars. Double-click to place bar 1. In Beat Map timing, click or drag a marker; Escape cancels, Alt-click keys the selected marker.");
}

void SoundAudioPlot::setPreviewView(std::vector<core::SoundWaveformBucket> waveform, std::function<void(double)> seek) {
  preview_ = true; preview_waveform_ = std::move(waveform); seek_ = std::move(seek);
  setMinimumHeight(70); setAccessibleName("Audio preview waveform"); setToolTip("Click or drag the waveform to seek");
}

void SoundAudioPlot::mousePressEvent(QMouseEvent* event) {
  if (preview_ && event->button() == Qt::LeftButton && data_ && seek_) {
    dragging_ = true; seek_(std::clamp((event->position().x() - 12) / std::max(1, width() - 24), 0.0, 1.0) * data_->duration); event->accept(); return;
  }
  if (event->button() == Qt::LeftButton && data_ && rhythm_ && rhythm_->timing == core::SoundRhythmTiming::beat_map && selected_) {
    const QRectF wave(8, 23, width() - 16, 42);
    if (wave.contains(event->position())) {
      double distance = 8; std::optional<std::size_t> hit;
      for (std::size_t i = 0; i < markers_.size(); ++i) {
        const double x = wave.left() + (markers_[i].time - intent_.offset_seconds + intent_.trim_start) / data_->duration * wave.width();
        if (std::abs(x - event->position().x()) < distance) { distance = std::abs(x - event->position().x()); hit = i; }
      }
      if (hit) { selected_(*hit); dragging_ = true; setFocus(); event->accept(); return; }
    }
  }
  QWidget::mousePressEvent(event);
}

void SoundAudioPlot::mouseMoveEvent(QMouseEvent* event) {
  if (preview_ && dragging_ && data_ && seek_) {
    seek_(std::clamp((event->position().x() - 12) / std::max(1, width() - 24), 0.0, 1.0) * data_->duration); event->accept(); return;
  }
  if (dragging_ && moved_ && data_) {
    moved_(intent_.offset_seconds - intent_.trim_start + (event->position().x() - 8) / std::max(1, width() - 16) * data_->duration);
    event->accept(); return;
  }
  QWidget::mouseMoveEvent(event);
}

void SoundAudioPlot::mouseReleaseEvent(QMouseEvent* event) {
  if (dragging_ && event->button() == Qt::LeftButton) { dragging_ = false; if (finished_) finished_(false); event->accept(); return; }
  QWidget::mouseReleaseEvent(event);
}

void SoundAudioPlot::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && dragging_) { dragging_ = false; if (finished_) finished_(true); event->accept(); return; }
  QWidget::keyPressEvent(event);
}

void SoundAudioPlot::mouseDoubleClickEvent(QMouseEvent* event) {
  const QRectF wave(8, 23, width() - 16, 42);
  if (event->button() == Qt::LeftButton && downbeat_ && data_ && wave.contains(event->position())) {
    downbeat_(std::clamp((event->position().x() - wave.left()) / wave.width(), 0.0, 1.0) * data_->duration);
    event->accept(); return;
  }
  QWidget::mouseDoubleClickEvent(event);
}

void SoundAudioPlot::paintEvent(QPaintEvent*) {
  QPainter painter(this); painter.fillRect(rect(), palette().base());
  if (preview_) {
    const QRectF area = rect().adjusted(12, 20, -12, -16);
    painter.setPen(QColor("#353941")); painter.drawLine(area.left(), area.center().y(), area.right(), area.center().y());
    painter.setPen(QColor("#8db6d8"));
    for (std::size_t i = 0; i < preview_waveform_.size(); ++i) {
      const auto& bucket = preview_waveform_[i]; const double x = area.left() + area.width() * double(i) / preview_waveform_.size();
      painter.drawLine(QPointF(x, area.center().y() - std::clamp(double(bucket.maximum), -1.0, 1.0) * area.height() / 2),
                       QPointF(x, area.center().y() - std::clamp(double(bucket.minimum), -1.0, 1.0) * area.height() / 2));
    }
    if (data_ && data_->duration > 0) { const auto x = area.left() + std::clamp(seconds_ / data_->duration, 0.0, 1.0) * area.width();
      painter.setPen(QPen(QColor("#f0f2f6"), 1.5)); painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom())); }
    return;
  }
  painter.setPen(palette().text().color());
  if (!data_) { painter.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap, "Load a WAV to inspect its waveform and frequency band"); return; }
  const QRectF wave(8, 23, width() - 16, 42), spectrum(8, 90, width() - 16, height() - 113);
  painter.drawText(8, 16, spectrum_ ? "Waveform" : "Beat grid · bars emphasized");
  if (spectrum_) painter.drawText(8, 83, "Combined spectrum · bands 1–4");
  painter.setPen(palette().mid().color()); painter.drawLine(wave.left(), wave.center().y(), wave.right(), wave.center().y());
  painter.setPen(palette().highlight().color());
  for (std::size_t i = 0; i < data_->waveform.size(); ++i) {
    const auto& bucket = data_->waveform[i];
    const double x = wave.left() + wave.width() * double(i) / data_->waveform.size();
    painter.drawLine(QPointF(x, wave.center().y() - std::clamp(double(bucket.maximum), -1.0, 1.0) * wave.height() / 2),
                     QPointF(x, wave.center().y() - std::clamp(double(bucket.minimum), -1.0, 1.0) * wave.height() / 2));
  }
  const auto offset = intent_.offset_seconds - intent_.trim_start;
  if (rhythm_) for (const auto& tick : core::sound_beat_grid(*rhythm_, offset,
      offset + data_->duration, std::max(1, int(wave.width() / 5)), markers_)) {
    auto color = palette().text().color(); color.setAlpha(tick.bar ? 165 : 55);
    painter.setPen(QPen(color, tick.bar ? 1.5 : 1.0));
    const double x = wave.left() + (tick.seconds - offset) / data_->duration * wave.width();
    painter.drawLine(QPointF(x, wave.top()), QPointF(x, wave.bottom()));
  }
  if (rhythm_ && rhythm_->timing == core::SoundRhythmTiming::beat_map && marker_ < markers_.size()) {
    const double x = wave.left() + (markers_[marker_].time - offset) / data_->duration * wave.width();
    if (x >= wave.left() && x <= wave.right()) { painter.setPen(QPen(palette().highlight().color(), 2)); painter.drawLine(QPointF(x, wave.top()), QPointF(x, wave.bottom())); }
  }
  painter.save(); painter.setClipRect(wave);
  const auto source_x = [&](double time) { return wave.left() + time / data_->duration * wave.width(); };
  painter.fillRect(QRectF(wave.left(), wave.top(), source_x(intent_.trim_start) - wave.left(), wave.height()), QColor(20, 20, 20, 150));
  painter.fillRect(QRectF(source_x(intent_.trim_end), wave.top(), wave.right() - source_x(intent_.trim_end), wave.height()), QColor(20, 20, 20, 150));
  if (rhythm_ && rhythm_->structure.scope >= core::SoundRhythmScope::sections) {
    const auto scene_time = [&](double beat) {
      beat += rhythm_->offset_beats;
      return rhythm_->timing == core::SoundRhythmTiming::beat_map ? core::sound_map_time_at(markers_, beat) : beat * 60.0 / rhythm_->bpm;
    };
    for (const auto& section : rhythm_->structure.sections) if (section.enabled && section.end > section.start) {
      const auto left = source_x(scene_time(section.start) - offset), right = source_x(scene_time(section.end) - offset);
      const QRectF band(left, wave.top(), right - left, 14);
      painter.fillRect(band, QColor(110, 170, 130, 120)); painter.setPen(palette().text().color());
      painter.drawText(band.adjusted(3, 0, -3, 0), Qt::AlignLeft | Qt::AlignVCenter,
          QString::fromStdString(core::sound_enum_name(section.label)));
    }
  }
  painter.restore();
  const auto time = core::sound_audio_time(*data_, intent_, seconds_);
  if (time) {
    painter.setPen(palette().text().color()); const double x = wave.left() + wave.width() * *time / data_->duration;
    painter.drawLine(QPointF(x, wave.top()), QPointF(x, wave.bottom()));
  }
  if (!spectrum_) {
    painter.setPen(palette().text().color());
    painter.drawText(QRectF(8, 69, width() - 16, 18), Qt::AlignLeft, "0 s");
    painter.drawText(QRectF(8, 69, width() - 16, 18), Qt::AlignRight, QString::number(data_->duration, 'f', 2) + " s");
    return;
  }
  const auto sample = time ? core::sound_spectrum_at(*data_, *time) : core::SoundSpectrumFrame{};
  bool solo{};
  for (std::size_t band = 0; band < core::kSoundBandPrefixes.size(); ++band) {
    const auto& intent = core::sound_audio_band(intent_, band); solo |= intent.enabled && intent.solo;
  }
  const std::array colors{QColor(95, 170, 245), QColor(245, 177, 85), QColor(150, 210, 125), QColor(200, 145, 225)};
  for (std::size_t i = 0; i < core::kSoundSpectrumCells; ++i) {
    const double x = spectrum.left() + spectrum.width() * double(i) / core::kSoundSpectrumCells;
    const double w = spectrum.width() / core::kSoundSpectrumCells;
    bool selected{};
    for (std::size_t band = 0; band < colors.size(); ++band) {
      const auto& intent = core::sound_audio_band(intent_, band);
      if (!intent.enabled || (solo && !intent.solo) || data_->edges[i] >= intent.high_hz ||
          data_->edges[i + 1] <= intent.low_hz || intent.low_hz >= intent.high_hz) continue;
      selected = true;
      auto color = colors[band]; color.setAlpha(30);
      painter.fillRect(QRectF(x, spectrum.top(), w + 1, spectrum.height()), color);
      painter.fillRect(QRectF(x, spectrum.top() + band * 3, w + 1, 2), colors[band]);
    }
    const double db = 20.0 * std::log10(std::max(1e-4, double(sample.peak[i])));
    const double h = std::clamp((db + 80.0) / 80.0, 0.0, 1.0) * spectrum.height();
    painter.fillRect(QRectF(x, spectrum.bottom() - h, w, h), selected ? palette().highlight() : palette().mid());
  }
  painter.setPen(palette().text().color());
  painter.drawText(QRectF(8, height() - 19, width() - 16, 16), Qt::AlignLeft, "0 Hz");
  painter.drawText(QRectF(8, height() - 19, width() - 16, 16), Qt::AlignRight, QString::number(data_->sample_rate / 2000.0, 'g', 4) + " kHz");
}

}  // namespace vecto::ui::windows
