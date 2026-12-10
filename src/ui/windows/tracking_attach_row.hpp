#pragma once
// The selected tracks' animatable attach offset (tracking.track.<id>.attach.x / .y) as one
// X/Y row of shared numeric scrub fields under the Tracks list: mixed values, multi-edit,
// key/field animation feedback, Auto Key and Reset through the shared authored bindings.
#include "vecto/core/document_value_types.hpp"
#include "edit_gesture.hpp"
#include <QtWidgets/QWidget>
#include <array>
#include <functional>
#include <vector>

namespace vecto::core { struct EditorServices; struct AnimationPropertyAddress; }
namespace vecto::ui { class NumericField; }
namespace vecto::ui::windows {
class AnimationKeyButton;
class TrackingAttachRow final : public QWidget {
 public:
  TrackingAttachRow(core::EditorServices&, std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  // The tracks the row edits (the list's track selection) and their displayed values.
  void refresh(core::Uuid tracker, std::vector<core::Uuid> tracks);
  [[nodiscard]] ui::NumericField* field(int axis) const noexcept { return fields_[std::size_t(axis)]; }
  [[nodiscard]] AnimationKeyButton* key(int axis) const noexcept { return keys_[std::size_t(axis)]; }
 private:
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(int axis) const;
  void edit(int axis, double value);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid tracker_;
  std::vector<core::Uuid> tracks_;
  std::array<ui::NumericField*, 2> fields_{};
  std::array<AnimationKeyButton*, 2> keys_{};
  bool refreshing_{};
  EditGesture gesture_;
};
} // namespace vecto::ui::windows
