#pragma once
// The selected surface tracks' job settings under the Tracks list (shown while a surface is
// selected): the motion model, the interior grid view toggle, and the tracking region and
// exclusion picked from a vector shape (a copy in surface UV; the pickers' clear buttons reset
// the region to the default and remove the exclusion). Point tracks in the selection are skipped.
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_value_types.hpp"
#include "object_reference_picker.hpp"
#include <QtWidgets/QWidget>
#include <functional>
#include <vector>

class QComboBox;
class QToolButton;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
class TrackingSurfaceRow final : public QWidget {
 public:
  TrackingSurfaceRow(core::EditorServices&, std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh(core::Uuid tracker, const std::vector<core::Uuid>& tracks);
  [[nodiscard]] QComboBox* model() const noexcept { return model_; }
  [[nodiscard]] QToolButton* grid() const noexcept { return grid_; }
  [[nodiscard]] ObjectReferencePicker* region() const noexcept { return region_; }
  [[nodiscard]] ObjectReferencePicker* exclusion() const noexcept { return exclusion_; }
 private:
  void report(const core::ActionResult&);
  void from_shape(std::optional<core::Uuid> shape, bool exclusion);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid tracker_;
  std::vector<core::Uuid> surfaces_; // the selected surface tracks
  QComboBox* model_{};
  QToolButton* grid_{};
  ObjectReferencePicker *region_{}, *exclusion_{};
  bool refreshing_{};
};
} // namespace vecto::ui::windows
