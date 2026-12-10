#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// Stage 12b: `storyboard_html` (job, no document change): every shot of a board rendered as a
// browser-playable video or a still, with an interactive index.html, into an absolute folder,
// through the Print Storyboard dialog's Export HTML export. `job`, `job_result` and `job_cancel`
// follow it; finished jobs are retained for 600 s, at most 8 in all, one running at a time.
class StoryboardHtmlJobs final {
 public:
  explicit StoryboardHtmlJobs(vecto::core::EditorServices&);
  ~StoryboardHtmlJobs();
  StoryboardHtmlJobs(const StoryboardHtmlJobs&) = delete;
  StoryboardHtmlJobs& operator=(const StoryboardHtmlJobs&) = delete;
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
