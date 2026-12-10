#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-036 FX Baker (docs/slices/API-036-fx-baker.md): `fx_bake_describe` (read: settings, frame range, bake state,
// folder, size on disk), `fx_bake` jobs (the inspector's Bake / Re-bake Stale through FxBakeJobs) and `fx_bake_clear`
// (Clear Bake: not undoable, touches only the Baker's files).
[[nodiscard]] bool fx_bake_method(const QString& method);

class FxBakeAutomation final {
 public:
  explicit FxBakeAutomation(vecto::core::EditorServices&);
  ~FxBakeAutomation();
  FxBakeAutomation(const FxBakeAutomation&) = delete;
  FxBakeAutomation& operator=(const FxBakeAutomation&) = delete;
  [[nodiscard]] QJsonObject describe(const QJsonObject& params);
  // `fx_bake` starts a job; `fx_bake_clear` runs at once.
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
