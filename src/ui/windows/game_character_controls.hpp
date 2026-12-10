#pragma once
// The Game Export section of Attributes › Object (GAME-004, GAME-045 decision D10, GAME-046;
// docs/features/game-character-export.md): the export settings of the selected defined
// character (Output Name, Deformation, Tolerance, then the folded ATLAS group with Atlas Scale
// and Padding, and GAME-044's Sizes, Page Size, Alpha and Shared Atlas). A defined character is the Game Character; the folding section shows under
// Character and Actions on its root only. Delivery configuration: one undo step per edit,
// never keyed (owner decision D5).
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/game_character_intent.hpp"

#include <QtWidgets/QWidget>

#include <array>
#include <functional>

class QCheckBox;  // GAME-044
class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui { class ScrubbableDoubleSpinBox; }

namespace vecto::ui::windows {
class GameCharacterSkinsControls;  // GAME-032

class GameCharacterControls final : public QWidget {
 public:
  GameCharacterControls(core::EditorServices& editor, std::function<void()> changed,
                        std::function<void(QString)> failed, QWidget* parent);
  // Visible rows (0 hides the section).
  int refresh();

 private:
  void edit(const std::function<void(core::GameCharacterIntent&)>& change);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid root_;
  bool refreshing_{};
  QLineEdit* name_{};
  QComboBox* deformation_{};  // GAME-046
  ui::ScrubbableDoubleSpinBox* tolerance_{};  // GAME-046
  QDoubleSpinBox* scale_{};
  QDoubleSpinBox* padding_{};
  // GAME-044: Sizes (0.5x, 1x, 2x), Page Size, Alpha and Shared Atlas, inside ATLAS.
  std::array<QCheckBox*, 3> sizes_{};
  QComboBox* page_size_{};
  QComboBox* alpha_{};
  QLineEdit* shared_atlas_{};
  GameCharacterSkinsControls* skins_{};  // GAME-032
};

}  // namespace vecto::ui::windows
