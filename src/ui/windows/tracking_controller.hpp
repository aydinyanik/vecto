#pragma once
#include "vecto/core/document_value_types.hpp"
#include <QtCore/QObject>
#include <functional>
#include <memory>
#include <vector>
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
// Exactly one owner per desktop/editor, independent of inspector lifetime/count.
// It also reports trackers whose footage source opened or changed: decoders open
// after a document loads without a document edit, so tracker rows/status refresh here.
// A finished Dense Point Cloud (TRACK-005) is read here on the image link job's worker, the
// Place path's Gaussian Splat decode, and handed back to the commands for its one undo step.
class TrackingController final : public QObject {
 public:
  TrackingController(core::EditorServices&, std::function<void()> changed,
      std::function<void(const std::vector<core::Uuid>&)> footage_changed = {}, QObject* parent = nullptr);
  ~TrackingController() override;

 private:
  struct DenseCloudLink;
  std::unique_ptr<DenseCloudLink> dense_;
};
}
