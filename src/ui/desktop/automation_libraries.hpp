#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <functional>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-019 asset library (docs/slices/API-019-libraries.md): `library_tag` (synchronous metadata write) and the
// jobs `library_query` (the library read and ranked on a worker), `library_save` (Save Selection to Library:
// packaged on a worker, committed with its library edit at the submitted state) and `library_place` (Insert
// Native Asset: resources collected on a worker, inserted through API-006's context at the submitted state).
[[nodiscard]] bool library_method(const QString& method);
class LibraryJobs final {
 public:
  // `changed` runs after a document commit (panel synchronization).
  LibraryJobs(vecto::core::EditorServices&, std::function<void()> changed);
  ~LibraryJobs();
  LibraryJobs(const LibraryJobs&) = delete;
  LibraryJobs& operator=(const LibraryJobs&) = delete;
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
