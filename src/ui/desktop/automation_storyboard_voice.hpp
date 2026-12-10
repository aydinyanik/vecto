#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// Storyboard voice-over (docs/features/storyboard-voice.md): `storyboard_voice` (job) speaks the
// Dialogue of a board's shots with their Voice, fitted to each shot, through the Storyboard's
// Generate Voice. Finished clips replace the shots' voice clips as one undo step ("Generate Voice").
// `job`, `job_result` and `job_cancel` follow it; finished jobs are kept for 600 s, at most 8,
// one running at a time.
class StoryboardVoiceJobs final {
 public:
  explicit StoryboardVoiceJobs(vecto::core::EditorServices&);
  ~StoryboardVoiceJobs();
  StoryboardVoiceJobs(const StoryboardVoiceJobs&) = delete;
  StoryboardVoiceJobs& operator=(const StoryboardVoiceJobs&) = delete;
  [[nodiscard]] QJsonObject submit(const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto_desktop::automation
