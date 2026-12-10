#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <functional>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-024 editorial (docs/slices/API-024-editorial.md): `editorial_describe` (read), `editorial_edit` (markers, clip
// timing, Retime Mode, audio output, exposure sheet; synchronous) and `editorial_import`/`editorial_export` as OTIO
// jobs: validated on the editor thread, the File menu's own OTIO preparation/serialization and atomic write on a
// worker, an import committed on the editor thread only while the automation state is still the submitted one.
[[nodiscard]] bool editorial_method(const QString& method);
[[nodiscard]] QJsonObject describe_editorial(vecto::core::EditorServices&, const QJsonObject& params);
class EditorialJobs final {
 public:
  // `changed` runs after a committed edit or import (panel synchronization).
  EditorialJobs(vecto::core::EditorServices&, std::function<void()> changed);
  ~EditorialJobs();
  EditorialJobs(const EditorialJobs&) = delete;
  EditorialJobs& operator=(const EditorialJobs&) = delete;
  [[nodiscard]] QJsonObject submit(const QString& method, const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();  // finishes a prepared job (editor thread)
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto_desktop::automation
