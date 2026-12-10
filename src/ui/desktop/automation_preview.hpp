#pragma once
#include <QtCore/QJsonObject>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
class PreviewJobs final {
 public:
  explicit PreviewJobs(vecto::core::EditorServices&);
  ~PreviewJobs();
  [[nodiscard]] QJsonObject submit(const QJsonObject&);
  [[nodiscard]] QJsonObject get(const QString& id, bool pixels, qint64 offset);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
