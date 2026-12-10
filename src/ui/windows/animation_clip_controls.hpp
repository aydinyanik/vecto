#pragma once

#include "edit_gesture.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/editor_services.hpp"

#include <functional>
#include <optional>
#include <vector>

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>

namespace vecto::ui::windows {

class AnimationClipEventsControls;  // GAME-031

// Attributes for the animation clips selected in Clips mode: the source's name, where the clip
// plays, its timing, Edit Source, Split, Duplicate, Make Unique, Flatten to Keys and Delete. Timing
// fields edit every selected clip. Help for clips lives here; clip bars have none.
class AnimationClipControls final : public QScrollArea {
 public:
  AnimationClipControls(core::EditorServices& editor, std::function<void()> changed,
                        std::function<void(QString)> failed, QWidget* parent = nullptr);

  void refresh();

 private:
  void after(const core::ActionResult& result);
  // Streams a timing change to every selected clip inside one gesture.
  void edit_timing(const std::function<void(core::AnimationClipTiming&)>& change, const char* label);
  void finish(bool cancel);
  // Root Motion's items and value for the selected clips.
  void refresh_root_motion(const std::vector<const core::AnimationClip*>& clips);
  // Action of and Loop for the selected clips' sources.
  void refresh_action(const std::vector<const core::AnimationClip*>& clips);
  [[nodiscard]] std::vector<core::Uuid> selected_sources() const;
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::optional<core::Uuid> target_;
  std::vector<core::Uuid> targets_;
  QLineEdit* name_{};
  QLabel* plays_on_{};
  QLabel* lane_{};
  QLabel* source_{};
  QLabel* bindings_{};
  // Action metadata of the selected clips' sources (GAME-003); never animated.
  QComboBox* action_of_{};
  QCheckBox* action_loop_{};
  ui::ScrubbableDoubleSpinBox* start_{};
  ui::ScrubbableDoubleSpinBox* end_{};
  ui::ScrubbableDoubleSpinBox* cycle_length_{};
  ui::ScrubbableDoubleSpinBox* blend_in_{};
  ui::ScrubbableDoubleSpinBox* blend_out_{};
  QCheckBox* repeat_{};
  QComboBox* before_{};
  QComboBox* after_{};
  QComboBox* root_motion_{};
  QPushButton* split_{};
  QPushButton* duplicate_{};
  QPushButton* make_unique_{};
  QPushButton* edit_source_{};
  QPushButton* flatten_{};
  QPushButton* delete_{};
  // GAME-031: the Events section of the one selected clip's Action.
  AnimationClipEventsControls* events_{};
  bool refreshing_{};
  // Timings when the gesture began, so each streamed edit applies to them, not to its own output.
  std::vector<std::pair<core::Uuid, core::AnimationClipTiming>> gesture_original_;
  EditGesture gesture_{editor_, [this](QString message) { if (failed_) failed_(std::move(message)); },
      [this](const core::ActionResult&) { gesture_original_.clear(); changed_(); refresh(); }};
};

}  // namespace vecto::ui::windows
