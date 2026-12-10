#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <functional>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// Point Cloud > Mesh (docs/features/gaussian-splats.md section 12): `splat_points` on one explicit
// Gaussian Splat (`target`) with an `action`:
//   status  a side-effect free read: {target, selected, running, message, fraction}
//   select  `mode` replace | add | toggle and exactly one of `points` (indices) or `box`
//           ({minimum: [x, y, z], maximum: [x, y, z]} in the object's own space)
//   clear   ends the target's point selection
//   delete  Delete Points: one undo step
//   mesh    starts the Mesh job; the desktop's own timer places the finished mesh as the one
//           "Mesh Points" step, which the job record then names in `created`
//   stop    the inspector's Stop: nothing is placed
[[nodiscard]] bool splat_points_method(const QString& method);
// `action: status` is served as a read: it needs no operation ID and no `expected` state.
[[nodiscard]] bool splat_points_read(const QString& method, const QJsonObject& params);

class SplatPointJobs final {
 public:
  // `changed` runs after a placed mesh (panel synchronization).
  SplatPointJobs(vecto::core::EditorServices&, std::function<void()> changed);
  ~SplatPointJobs();
  SplatPointJobs(const SplatPointJobs&) = delete;
  SplatPointJobs& operator=(const SplatPointJobs&) = delete;
  [[nodiscard]] QJsonObject read(const QJsonObject& params);
  // select, clear, delete and stop run at once; mesh starts a job.
  [[nodiscard]] QJsonObject submit(const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();  // records a finished Mesh job (editor thread)
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto_desktop::automation
