#pragma once
#include "vecto/core/sound_audio.hpp"
#include <QPainter>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QWidget>
#include <algorithm>

namespace vecto::ui::windows {
class SoundAudioPlot final : public QWidget {
 public:
  explicit SoundAudioPlot(QWidget* parent = nullptr);
  void refresh(std::shared_ptr<const core::SoundAudioData> data, core::SoundAudioIntent intent, double seconds,
               std::optional<core::SoundRhythmIntent> rhythm = {}, std::span<const core::SoundBeatMarker> markers = {});
  void setMarkerEditing(std::function<void(std::size_t)> selected, std::function<void(double)> moved, std::function<void(bool)> finished);
  void setMarkerSelection(std::size_t index);
  void setBeatView(std::function<void(double)> downbeat);
  void setPreviewView(std::vector<core::SoundWaveformBucket>, std::function<void(double)> seek);
 protected:
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void paintEvent(QPaintEvent*) override;
 private:
  std::shared_ptr<const core::SoundAudioData> data_;
  core::SoundAudioIntent intent_;
  double seconds_{};
  std::optional<core::SoundRhythmIntent> rhythm_;
  std::vector<core::SoundBeatMarker> markers_;
  std::size_t marker_{};
  bool dragging_{};
  std::function<void(std::size_t)> selected_;
  std::function<void(double)> moved_;
  std::function<void(bool)> finished_;
  bool spectrum_{true};
  std::function<void(double)> downbeat_;
  bool preview_{};
  std::vector<core::SoundWaveformBucket> preview_waveform_;
  std::function<void(double)> seek_;
};
} // namespace vecto::ui::windows
