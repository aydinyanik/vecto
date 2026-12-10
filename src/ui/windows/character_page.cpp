#include "character_page.hpp"

#include "character_actions_controls.hpp"
#include "character_controls.hpp"
#include "game_character_controls.hpp"

#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

CharacterPage::CharacterPage(core::EditorServices& editor, std::function<void()> changed,
                             std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent) {
  setObjectName(QStringLiteral("CharacterPage"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(4);
  // The Character Definition of this character root, or of the character this Null is part of.
  character_ = new CharacterControls(editor, changed, failed, this);
  layout->addWidget(character_);
  // The Actions of a defined character's root (GAME-003, GAME-046).
  actions_ = new CharacterActionsControls(editor, changed, failed, this);
  layout->addWidget(actions_);
  // GAME-004, GAME-045: the Game Export settings of a defined character.
  game_character_ = new GameCharacterControls(editor, changed, failed, this);
  layout->addWidget(game_character_);
  layout->addStretch(1);
}

bool CharacterPage::available(const core::EditorServices& editor) {
  const auto& primary = editor.session.inspected_selection().primary;
  const auto& document = editor.session.document();
  return primary && core::null_display_of(document, *primary) && document.characters.containing(*primary);
}

void CharacterPage::refresh() {
  // Each part hides itself when it does not apply; the Definition also ends chain editing on the
  // canvas once nothing of a character is selected.
  character_->refresh();
  actions_->refresh();
  game_character_->refresh();
}

}  // namespace vecto::ui::windows
