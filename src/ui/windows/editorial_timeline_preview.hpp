#pragma once
#include "audio/sound_audio_output.hpp"
#include "timeline_audio_audition.hpp"
#include "vecto/core/editor_types.hpp"
#include <QtCore/QTimer>
#include <QtWidgets/QAbstractButton>
#include <future>
#include <stop_token>

namespace vecto::ui::windows {
class MixClipLight;
// A separate transport monitor, independent of the selected Sound effector.
class EditorialTimelinePreview final : public QObject {
 public:
  EditorialTimelinePreview(core::EditorServices& editor, QAbstractButton* toggle, std::function<void(QString)> error,
                           MixClipLight* light = nullptr);
  ~EditorialTimelinePreview() override;
 private:
  void synchronize();
  void report_stream();
  core::EditorServices& editor_; QAbstractButton* toggle_; std::function<void(QString)> error_;
  core::Uuid board_; std::uint64_t session_{},revision_{};
  core::Uuid job_board_; std::uint64_t job_session_{};  // context the running job prepares
  std::shared_ptr<const core::Document> snapshot_;
  std::shared_ptr<const core::EditorialAudioMix> mix_; audio::SoundAudioOutput output_; QTimer timer_;
  std::stop_source stop_;
  std::future<std::shared_ptr<const core::EditorialAudioMix>> job_;
  TimelineAudioAudition audition_;
  std::uint64_t underruns_{};
  MixClipLight* light_{};
  std::string stream_error_;
};
} // namespace vecto::ui::windows
