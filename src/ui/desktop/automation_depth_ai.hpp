#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// Depth (AI) models and analysis, through the same code as the model manager and the Field's
// status row. `depth_model_list` and `depth_status` are reads, `depth_model_install` starts a
// job and `depth_model_remove` runs at once. None of them change the document.
[[nodiscard]] bool depth_ai_method(const QString& method);

class DepthAiAutomation final {
 public:
  explicit DepthAiAutomation(vecto::core::EditorServices&);
  ~DepthAiAutomation();
  DepthAiAutomation(const DepthAiAutomation&) = delete;
  DepthAiAutomation& operator=(const DepthAiAutomation&) = delete;
  [[nodiscard]] QJsonObject models();
  [[nodiscard]] QJsonObject status(const QJsonObject& params);
  [[nodiscard]] QJsonObject submit(const QString& method, const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();  // Publishes finished installs (editor thread).

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto_desktop::automation
