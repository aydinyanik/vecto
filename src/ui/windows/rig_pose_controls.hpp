#pragma once
// Attributes rows of a Poses tag (vecto/core/rig_poses.hpp, rigging Stage 10c): one
// keyable weight per pose with its pose commands, and Capture Pose, Go to Neutral and
// Set Neutral. Shown while exactly one Poses tag is selected.
#include "constraint_kind_controls.hpp"

#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <functional>
#include <vector>

namespace vecto::ui::windows {

class RigPoseControls final : public QWidget {
 public:
  RigPoseControls(core::EditorServices& editor, ConstraintKindControls::Hooks hooks, QWidget* parent);
  void refresh(const core::ConstraintTag& tag);
  // Save to Library… (Assets panel, rigging Stage 11b); hidden while unset.
  std::function<void(const core::Uuid& tag, const core::Uuid& pose)> save_to_library;

 private:
  struct PoseRow final {
    core::Uuid pose;
    std::string name;
    ui::NumericField* weight{};
    AnimationKeyButton* key{};
  };
  void rebuild(const core::ConstraintTag& tag);
  void pose_menu(const core::Uuid& pose, QWidget* anchor);
  void report(const core::ActionResult& result);

  core::EditorServices& editor_;
  ConstraintKindControls::Hooks hooks_;
  core::Uuid tag_;
  QVBoxLayout* rows_layout_{};
  QLabel* empty_{};
  QPushButton *capture_{}, *neutral_{}, *set_neutral_{};
  std::vector<PoseRow> rows_;
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
