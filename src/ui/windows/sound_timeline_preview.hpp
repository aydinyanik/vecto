#pragma once
#include "audio/sound_audio_output.hpp"
#include "timeline_audio_audition.hpp"
#include "vecto/core/editor_types.hpp"
#include <QCheckBox>
#include <QFileInfo>
#include <QLabel>
#include <QTimer>
#include <QVBoxLayout>

namespace vecto::ui::windows {
// One opt-in monitor follows the last selected Sound with a WAV, including while its
// inspector is hidden. Navigation state is never authored or added to history.
class SoundTimelinePreview final : public QWidget {
 public:
  explicit SoundTimelinePreview(core::EditorServices& editor, QWidget* parent = nullptr);
  void refresh(std::span<const core::Uuid> selected);
  bool has_source() const;
 private:
  void check_context();
  void synchronize();
  core::EditorServices& editor_;
  core::Uuid document_, board_;
  std::optional<core::Uuid> owner_;
  audio::SoundAudioOutput output_;
  QCheckBox* toggle_{};
  QLabel* status_{};
  QTimer timer_;
  TimelineAudioAudition audition_;
};
} // namespace vecto::ui::windows
