// GAME-032: Skins of a defined character (DrawingLayerCommands; game_character_skins.hpp).
// New Skin from Current, Rename and Delete each replace the Character Definition in one undo
// step. Active Skin is a keyable property (kGameCharacterActiveSkin) edited through the shared
// property path, so these commands never key.
#include "vecto/core/drawing_layer_commands.hpp"

#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/game_character_skins.hpp"

#include <algorithm>

namespace vecto::core {

namespace {

ActionResult failure(std::string message) {
  return {false, std::move(message)};
}

}  // namespace

ActionResult DrawingLayerCommands::new_game_character_skin(const Uuid& owner) {
  if (!editor_.session_.document_open) return failure("No document is open");
  if (editor_.session_.transaction) return failure("Finish the active edit before making a Skin");
  const auto& doc = editor_.session_.document;
  const auto* current = doc.characters.find(owner);
  if (!current) return failure(std::string(kGameExportNeedsCharacter));
  if (current->game_export.skins.size() >= kGameCharacterMaximumSkins) return failure("This character has 256 Skins");
  // What the canvas shows at the current frame: keyed Show drawings and the active Skin.
  std::vector<Uuid> owners = game_character_drawing_layers(doc, owner);
  owners.push_back(owner);
  auto shown = sampled_owners_at_frame(doc, editor_.timeline_.current_frame, owners).scratch();
  apply_game_character_skins(shown);
  auto entries = game_character_skin_from_current(shown, owner);
  if (entries.empty())
    return failure("No Drawing Layer in this character picks a drawing. Pick one in each Drawing Layer's "
                   "Show drawing first.");
  auto definition = *current;
  auto& skins = definition.game_export.skins;
  skins.push_back({make_uuid_v7(), unique_game_character_skin_name(skins, "Skin"), std::move(entries)});
  return set_character_definition(std::move(definition), "New Skin from Current");
}

ActionResult DrawingLayerCommands::rename_game_character_skin(const Uuid& owner, const Uuid& skin, std::string name) {
  if (editor_.session_.transaction) return failure("Finish the active edit before renaming a Skin");
  const auto* current = editor_.session_.document.characters.find(owner);
  if (!current) return failure(std::string(kGameExportNeedsCharacter));
  auto definition = *current;
  auto& skins = definition.game_export.skins;
  const auto found = std::ranges::find(skins, skin, &GameCharacterSkin::id);
  if (found == skins.end()) return failure("This character has no such Skin");
  if (name.empty() || name.size() > kGameCharacterMaximumSkinNameBytes)
    return failure("A Skin name has 1 to 128 characters");
  if (found->name == name) return {true, {}};
  if (std::ranges::any_of(skins, [&](const GameCharacterSkin& other) { return other.name == name; }))
    return failure("Another Skin of this character is named \"" + name + "\"");
  found->name = std::move(name);
  return set_character_definition(std::move(definition), "Rename Skin");
}

ActionResult DrawingLayerCommands::delete_game_character_skin(const Uuid& owner, const Uuid& skin) {
  if (editor_.session_.transaction) return failure("Finish the active edit before deleting a Skin");
  const auto* current = editor_.session_.document.characters.find(owner);
  if (!current) return failure(std::string(kGameExportNeedsCharacter));
  auto definition = *current;
  auto& skins = definition.game_export.skins;
  if (std::erase_if(skins, [&](const GameCharacterSkin& item) { return item.id == skin; }) == 0)
    return failure("This character has no such Skin");
  // Active Skin's keys that chose it keep its id and show None (CharacterFamily::set_active_skin).
  if (definition.game_export.active_skin == skin) definition.game_export.active_skin = {};
  return set_character_definition(std::move(definition), "Delete Skin");
}

}  // namespace vecto::core
