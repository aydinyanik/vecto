#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// 3D particle disk cache (particles-3d.md 7.7) through the inspector's own ParticleCacheJobs:
// `particle_cache_describe` (read: baked range, size, job state, file), `particle_cache_bake`
// and `particle_cache_export` jobs (Bake Cache and Export Alembic) and `particle_cache_clear`
// (Clear Cache: not undoable, removes only the cache files). A finished bake turns Use Cache on
// in one undoable step, as in the inspector. Retime settings are ordinary `particles3d.cache*`
// properties on the generic property path.
[[nodiscard]] bool particle_cache_method(const QString& method);

class ParticleCacheAutomation final {
 public:
  explicit ParticleCacheAutomation(vecto::core::EditorServices&);
  ~ParticleCacheAutomation();
  ParticleCacheAutomation(const ParticleCacheAutomation&) = delete;
  ParticleCacheAutomation& operator=(const ParticleCacheAutomation&) = delete;
  [[nodiscard]] QJsonObject describe(const QJsonObject& params);
  // Bake and export start a job; clear runs at once.
  [[nodiscard]] QJsonObject submit(const QString& method, const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();  // records finished jobs (editor thread)
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto_desktop::automation
