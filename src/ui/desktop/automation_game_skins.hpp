#pragma once
// GAME-032: Skins of a defined character over the bridge (automation_game_skins.cpp).
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>

namespace vecto::core {
class Document;
struct EditorServices;
struct GameCharacterIntent;
}  // namespace vecto::core

namespace vecto_desktop::automation {

// `character_edit` kind `game_skin`: {root, action: "new" | "rename" | "delete", skin, name,
// expected}. One undo step; returns the character's `skins`, `active_skin` and, for "new", the
// new Skin's id as `skin`.
[[nodiscard]] QJsonObject game_skin_mutation(const QJsonObject& params, vecto::core::EditorServices&);
// The Skins as described: [{id, name, entries: [{layer, drawing}]}] with each Skin's `summary`
// ("Hat: Helmet, Weapon: Sword") when `document` is given, and Active Skin's base value (a Skin
// id, or null for None).
[[nodiscard]] QJsonArray game_character_skins_json(const vecto::core::Document* document,
                                                   const vecto::core::GameCharacterIntent&);
[[nodiscard]] QJsonValue game_character_active_skin_json(const vecto::core::GameCharacterIntent&);

}  // namespace vecto_desktop::automation
