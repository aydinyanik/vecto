#pragma once
#include "sound_audio_plot.hpp"
#include "sound_beat_map_controls.hpp"
#include "vecto/core/editor_types.hpp"
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace vecto::ui::windows {
class SoundBeatControls final : public QWidget {
 public:
  SoundBeatControls(core::EditorServices& editor, std::function<void()> changed,
      std::function<void(QString)> failed, std::function<void()> load,
      std::function<void()> update, std::function<void()> cancel, QWidget* parent = nullptr, std::function<void()> preview = {});
  void refresh(const std::vector<core::Uuid>& owners, bool busy, const QString& source_status);
 private:
  QPushButton* button(QHBoxLayout* row, const QString& text, const char* name, std::function<void()> action);
  void apply(const core::SoundBeatGridEdit& edit);
  void tap();
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid document_;
  std::vector<core::Uuid> owners_;
  std::vector<double> taps_;
  QElapsedTimer clock_;
  std::shared_ptr<const core::SoundAudioData> estimate_;
  QLabel* info_{};
  QPushButton *load_{}, *update_{}, *cancel_{}, *use_{}, *half_{}, *double_{}, *tap_{}, *here_{};
  SoundAudioPlot* plot_{};
  SoundBeatMapControls* map_{};
  AnimationKeyButton* plot_key_{};
  bool busy_{}, mapped_{};
  QString source_status_;
};
} // namespace vecto::ui::windows
