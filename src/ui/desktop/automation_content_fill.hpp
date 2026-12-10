#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <functional>
#include <memory>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-037 (docs/slices/API-037-content-fill-rasterize.md): `paint_content_fill` jobs. The Pixel Select context bar's
// Content-Aware Fill on an explicit layer's active pixel selection: planned on the editor thread, synthesized on a
// worker with its stop token, committed in one undo step only while the layer pixels and selection are unchanged.
[[nodiscard]] bool content_fill_method(const QString& method);

class ContentFillJobs final {
 public:
  // `changed` runs after a committed fill (panel synchronization).
  ContentFillJobs(vecto::core::EditorServices&, std::function<void()> changed);
  ~ContentFillJobs();
  ContentFillJobs(const ContentFillJobs&) = delete;
  ContentFillJobs& operator=(const ContentFillJobs&) = delete;
  [[nodiscard]] QJsonObject submit(const QJsonObject& params);
  [[nodiscard]] bool owns(const QString& id);
  [[nodiscard]] QJsonObject get(const QString& id);
  [[nodiscard]] QJsonObject cancel(const QString& id);
  void tick();  // commits a finished fill once no edit is in progress (editor thread)
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto_desktop::automation
