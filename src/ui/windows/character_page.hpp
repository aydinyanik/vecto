#pragma once

#include "vecto/core/editor_services.hpp"

#include <QtWidgets/QWidget>

#include <functional>

namespace vecto::ui::windows {

class CharacterControls;
class CharacterActionsControls;
class GameCharacterControls;

// The Character tab of a selected Null that is a character's root or one of its parts: the
// Character Definition, the character's Actions and its Game Export settings, apart from the
// Null's own Display and Compositing on the Object tab.
class CharacterPage final : public QWidget {
 public:
  CharacterPage(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed,
                QWidget* parent = nullptr);

  // Whether the inspected selection gets this tab: its primary object is a Null inside a defined character.
  [[nodiscard]] static bool available(const core::EditorServices& editor);
  void refresh();

 private:
  CharacterControls* character_{};
  CharacterActionsControls* actions_{};
  GameCharacterControls* game_character_{};
};

}  // namespace vecto::ui::windows
