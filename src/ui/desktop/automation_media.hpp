#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <functional>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-018 images and media (docs/slices/API-018-media.md): `media_describe` (read), `media_reset_size`
// (synchronous edit), and `media_place`/`media_relink`/`media_interpret` as preparation jobs: validated on the editor thread,
// prepared on a worker with the desktop's own code (ImageLinkJob, SVG/Photoshop preparation), committed on
// the editor thread only while the automation state is still the submitted one.
[[nodiscard]] bool media_method(const QString& method);
[[nodiscard]] QJsonObject describe_media(vecto::core::EditorServices&, const QJsonObject& params);
// `media_scan_defects` (NaN Cleanup's Scan Frames): decodes every image-sequence frame of the targets
// not checked yet and returns each target's NaN/Inf defects. Read-only; blocks until the scan ends.
[[nodiscard]] QJsonObject scan_media_defects(vecto::core::EditorServices&, const QJsonObject& params);
class MediaJobs final {
 public:
  // `changed` runs after a commit (panel synchronization).
  MediaJobs(vecto::core::EditorServices&, std::function<void()> changed);
  ~MediaJobs();
  MediaJobs(const MediaJobs&) = delete;
  MediaJobs& operator=(const MediaJobs&) = delete;
  [[nodiscard]] QJsonObject submit(const QString& method, const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();  // commits a prepared job (editor thread)
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto_desktop::automation
