#pragma once
#include "reference_preview_data.hpp"
#include "audio/sound_audio_output.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>
#include <QtCore/QThreadPool>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>
#include <functional>

class QLabel;
class QSlider;
class QToolButton;
namespace vecto::ui::windows {
class ReferencePreviewCanvas;
class SoundAudioPlot;
class ReferencePreview final : public QWidget {
 public:
  explicit ReferencePreview(QWidget* parent);
  ~ReferencePreview() override;
  void open(ReferencePreviewInput, QPoint anchor);
  using Loader = std::function<ReferencePreviewData(std::stop_token)>;
  void open(Loader, const QString& name, QPoint anchor, bool audio_only = false);
  // Shows `content` (a Data Source's options and table) instead of a media preview. The popup
  // keeps the widget until another one replaces it.
  void openWidget(QWidget* content, const QString& name, QPoint anchor, QSize size);
  [[nodiscard]] double position() const;
  [[nodiscard]] bool playing() const { return playing_; }
 protected:
  void closeEvent(QCloseEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void resizeEvent(QResizeEvent*) override;
 private:
  void ready(std::shared_ptr<ReferencePreviewData>, const QString& error);
  void tick();
  void seek(double);
  void set_playing(bool);
  void sync_audio();
  void cancel();
  void place(QPoint anchor);
  ReferencePreviewCanvas* canvas_{};
  SoundAudioPlot* waveform_{};
  QWidget* transport_{};
  QPointer<QWidget> content_;
  QToolButton *close_{}, *play_{}, *mute_{};
  QSlider* scrub_{};
  QLabel *time_{}, *status_{};
  QThreadPool pool_;
  std::stop_source stop_;
  QTimer timer_;
  QElapsedTimer clock_;
  audio::SoundAudioOutput output_;
  std::shared_ptr<ReferencePreviewData> data_;
  std::uint64_t generation_{}, seek_generation_{};
  double position_{}, rendered_{-1};
  bool playing_{}, frame_pending_{}, muted_{}, audio_failed_{};
};
}
