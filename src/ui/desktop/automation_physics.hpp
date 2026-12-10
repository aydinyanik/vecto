#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <functional>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-027 physics (docs/slices/API-027-physics.md): `physics_describe` (read), `physics_create` and `physics_edit`
// (one native step on the editor thread) and `physics_bake` jobs (worker preparation, commit at the planned state).
[[nodiscard]] QJsonObject describe_physics(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool physics_method(const QString& method);
[[nodiscard]] QJsonObject physics_mutation(const QString& method, const QJsonObject& params, vecto::core::EditorServices&);

class PhysicsJobs final {
 public:
  // `changed` runs after a committed bake (panel synchronization).
  PhysicsJobs(vecto::core::EditorServices&, std::function<void()> changed);
  ~PhysicsJobs();
  PhysicsJobs(const PhysicsJobs&) = delete;
  PhysicsJobs& operator=(const PhysicsJobs&) = delete;
  // `physics_create`/`physics_edit` run at once; `physics_bake` starts a job.
  [[nodiscard]] QJsonObject submit(const QString& method, const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();  // commits a prepared bake (editor thread)
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto_desktop::automation
