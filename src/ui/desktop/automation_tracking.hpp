#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <functional>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-028 motion tracking (docs/slices/API-028-tracking.md): `tracking_describe` / `tracking_samples` (reads),
// `tracking_edit` (one native step on the editor thread) and `tracking_track` jobs (a point-tracking run the desktop's
// tracking timer accepts).
[[nodiscard]] bool tracking_method(const QString& method);

class TrackingJobs final {
 public:
  // `changed` runs after an accepted run (panel synchronization).
  TrackingJobs(vecto::core::EditorServices&, std::function<void()> changed);
  ~TrackingJobs();
  TrackingJobs(const TrackingJobs&) = delete;
  TrackingJobs& operator=(const TrackingJobs&) = delete;
  [[nodiscard]] QJsonObject read(const QString& method, const QJsonObject& params);
  // `tracking_edit` runs at once; `tracking_track` starts a job.
  [[nodiscard]] QJsonObject submit(const QString& method, const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();  // records a finished run (editor thread)
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto_desktop::automation
