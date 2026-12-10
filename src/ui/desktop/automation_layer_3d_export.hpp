#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// File > Export 3D Layer (docs/features/alembic.md section 14) through the Export tab's own
// Layer3DExportJobs: `layer_3d_export_describe` (read: the layer's export settings, choices and
// the last export's state) and the `layer_3d_export` job (writes the Alembic file). Settings are
// the ordinary `layer_3d_export.*` properties on the generic property path (not animated).
[[nodiscard]] bool layer_3d_export_method(const QString& method);

class Layer3DExportAutomation final {
 public:
  explicit Layer3DExportAutomation(vecto::core::EditorServices&);
  ~Layer3DExportAutomation();
  Layer3DExportAutomation(const Layer3DExportAutomation&) = delete;
  Layer3DExportAutomation& operator=(const Layer3DExportAutomation&) = delete;
  [[nodiscard]] QJsonObject describe(const QJsonObject& params);
  [[nodiscard]] QJsonObject submit(const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();  // records finished jobs (editor thread)
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto_desktop::automation
