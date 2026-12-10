#pragma once
// Live thumbnails of Material objects in the Materials panel's Procedural group
// (docs/features/procedural-materials.md, section 9): the Material's Base Color as evaluated,
// rasterized off the UI thread by the shared artboard thumbnail rasterizer. An unchanged
// Material keeps its image; a changed one keeps showing the previous image until the new one
// arrives. Disposable previews, never document intent.

#include "vecto/core/evaluator.hpp"

#include <QtCore/QPointer>
#include <QtGui/QImage>

#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

class QObject;

namespace vecto::ui::windows {

class MaterialObjectThumbnails final {
 public:
  // `owner` receives the finished images (on its thread); `updated` runs after each.
  explicit MaterialObjectThumbnails(QObject* owner);
  std::function<void()> updated;
  // The image of Material `material` in `scene` (its Base Color capture when a mesh reads it,
  // else what the scene draws for it), `height` pixels tall; null until the first arrives.
  [[nodiscard]] QImage lookup(const core::EvaluatedScene& scene, const core::Uuid& material, int height);
  void retain(const std::vector<core::Uuid>& materials);

 private:
  struct Entry final {
    std::vector<core::DrawItem> items;
    QImage image;
    std::uint64_t request{};
  };
  using Entries = std::unordered_map<core::Uuid, Entry>;
  QPointer<QObject> owner_;
  std::shared_ptr<Entries> entries_ = std::make_shared<Entries>();
  std::uint64_t requests_{};
};

}  // namespace vecto::ui::windows
