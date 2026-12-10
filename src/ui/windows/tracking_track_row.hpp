#pragma once
// The selected tracks' Enabled (animatable tracking.track.<id>.enabled, Step) and Key Smooth
// (job setting) as one compact row under the Tracks list: mixed values and multi-edit across
// the selected tracks; Enabled carries the shared key/field animation feedback, Auto Key,
// context keying and Reset; Key Smooth is a shared numeric scrub field (one undo step).
#include "vecto/core/document_value_types.hpp"
#include "edit_gesture.hpp"
#include <QtWidgets/QWidget>
#include <cstdint>
#include <functional>
#include <vector>

namespace vecto::core { struct EditorServices; struct AnimationPropertyAddress; }
namespace vecto::ui { class NumericField; }
namespace vecto::ui::windows {
class AnimationKeyButton;
class MixedStateCheckBox;
class TrackingTrackRow final : public QWidget {
 public:
  TrackingTrackRow(core::EditorServices&, std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh(core::Uuid tracker, std::vector<core::Uuid> tracks);
  [[nodiscard]] MixedStateCheckBox* enabled() const noexcept { return enabled_; }
  [[nodiscard]] AnimationKeyButton* enabled_key() const noexcept { return enabled_key_; }
  [[nodiscard]] ui::NumericField* key_smooth() const noexcept { return key_smooth_; }
 private:
  // The Enabled key button's targets: the unlocked selected tracks (a locked track's Enabled is
  // never keyed); all locked: those, so the button shows them disabled. `locked` counts the skipped.
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::size_t* locked = nullptr) const;
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid tracker_;
  std::vector<core::Uuid> tracks_;
  MixedStateCheckBox* enabled_{};
  AnimationKeyButton* enabled_key_{};
  ui::NumericField* key_smooth_{};
  bool refreshing_{};
  std::uint64_t key_revision_{}; // the document revision before a key button command
  EditGesture gesture_;
};
} // namespace vecto::ui::windows
