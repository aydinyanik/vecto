#pragma once
// The Retarget Pose rows of the Character section (retargeting slice R1; plan section
// 10.1): the stored pose that lines characters up for transfer. Set from Current Pose
// and Use Rest Pose change what is stored; Reset Rig to Retarget Pose moves the rig back
// into it. Rig setup, never animated.
#include "vecto/core/action_result.hpp"
#include "vecto/core/character_definition.hpp"

#include <QtWidgets/QWidget>

#include <functional>

class QLabel;
class QPushButton;
namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {

class CharacterPoseControls final : public QWidget {
 public:
  CharacterPoseControls(core::EditorServices& editor, std::function<void(const core::ActionResult&)> report,
                        QWidget* parent);
  // `pending`: a suggestion is shown, so the stored pose cannot change until Accept or Discard.
  void refresh(const core::CharacterDefinition& definition, bool pending);

 private:
  core::EditorServices& editor_;
  std::function<void(const core::ActionResult&)> report_;
  core::Uuid owner_;
  QLabel* state_{};
  QPushButton *capture_{}, *clear_{}, *apply_{};
};

}  // namespace vecto::ui::windows
