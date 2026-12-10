// Game Export settings of a defined character (GAME-004, GAME-045 decision D10;
// DrawingLayerCommands). A defined character is the Game Character: the settings live in its
// Character Definition. Delivery configuration: saved and undoable, never keyed (D5).
#include "vecto/core/drawing_layer_commands.hpp"

#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"

namespace vecto::core {

ActionResult DrawingLayerCommands::set_game_export(const Uuid& owner, GameCharacterIntent settings) {
  const auto failure = [](std::string message) { return ActionResult{false, std::move(message)}; };
  if (!editor_.session_.document_open) return failure("No document is open");
  if (editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before changing the Game Export settings");
  const auto* current = editor_.session_.document.characters.find(owner);
  if (!current) return failure(std::string(kGameExportNeedsCharacter));
  if (current->game_export == settings) return {true, {}};
  if (!valid_game_character(settings))
    return failure("Output Name may use letters, digits, spaces, '-', '_' and '.'; Atlas Scale is 10% to 800%; "
                   "Padding is 0 to 64 pixels");
  auto definition = *current;
  definition.game_export = std::move(settings);
  return set_character_definition(std::move(definition), "Edit Game Export");
}

}  // namespace vecto::core
