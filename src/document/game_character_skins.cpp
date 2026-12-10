// GAME-032: Skins in a document (game_character_skins.hpp).
#include "vecto/core/game_character_skins.hpp"

#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/drawing_sheet.hpp"

#include <algorithm>

namespace vecto::core {

namespace {

// Whether `node` lies inside the character rooted at `owner` (the root itself excluded).
bool inside(const Document& document, const Uuid& owner, const Uuid& node) {
  for (auto parent = document.parent_of(node); parent; parent = document.parent_of(*parent))
    if (*parent == owner) return true;
  return false;
}

// Whether the pair still names a Drawing Layer inside the character and one of its drawings.
bool usable(const Document& document, const Uuid& owner, const GameCharacterSkinEntry& entry) {
  const auto* group = document.find_group(entry.layer);
  if (!group || !group->drawing_sheet || !inside(document, owner, entry.layer)) return false;
  return std::ranges::find(group->children, entry.drawing) != group->children.end();
}

void collect_layers(const Document& document, const Uuid& node, std::vector<Uuid>& out) {
  const auto* children = document.children_of(node);
  if (!children) return;
  for (const auto& child : *children) {
    const auto* group = document.find_group(child);
    if (group && group->drawing_sheet) out.push_back(child);
    collect_layers(document, child, out);
  }
}

}  // namespace

void apply_game_character_skins(Document& snapshot, std::vector<Uuid>* changed) {
  for (const auto& definition : snapshot.characters.all()) {
    if (changed && !definition.game_export.skins.empty() &&
        std::ranges::find(*changed, definition.owner) != changed->end())
      for (const auto& listed : definition.game_export.skins)
        for (const auto& entry : listed.entries)
          if (std::ranges::find(*changed, entry.layer) == changed->end()) changed->push_back(entry.layer);
    const auto* skin = find_game_character_skin(definition.game_export.skins, definition.game_export.active_skin);
    if (!skin) continue;
    for (const auto& entry : skin->entries) {
      if (!usable(snapshot, definition.owner, entry)) continue;
      if (snapshot.find_group(entry.layer)->drawing_sheet->show == entry.drawing) continue;
      snapshot.mutable_find<GroupIntent>(entry.layer)->drawing_sheet->show = entry.drawing;
    }
  }
}

std::vector<Uuid> game_character_drawing_layers(const Document& document, const Uuid& owner) {
  std::vector<Uuid> layers;
  collect_layers(document, owner, layers);
  return layers;
}

std::vector<GameCharacterSkinEntry> game_character_skin_from_current(const Document& shown, const Uuid& owner) {
  std::vector<GameCharacterSkinEntry> entries;
  for (const auto& layer : game_character_drawing_layers(shown, owner)) {
    const auto& drawing = shown.find_group(layer)->drawing_sheet->show;
    if (!drawing.empty()) entries.push_back({layer, drawing});
  }
  return entries;
}

std::string game_character_skin_summary(const Document& document, const GameCharacterSkin& skin) {
  std::string text;
  for (const auto& entry : skin.entries) {
    if (!document.contains_node(entry.layer) || !document.contains_node(entry.drawing)) continue;
    if (!text.empty()) text += ", ";
    text += std::string(document.name_of(entry.layer)) + ": " + std::string(document.name_of(entry.drawing));
  }
  return text;
}

std::string unique_game_character_skin_name(const std::vector<GameCharacterSkin>& skins, const std::string& base) {
  const auto used = [&](const std::string& name) {
    return std::ranges::any_of(skins, [&](const GameCharacterSkin& skin) { return skin.name == name; });
  };
  if (!used(base)) return base;
  for (std::size_t number = 2;; ++number)
    if (auto name = base + " " + std::to_string(number); !used(name)) return name;
}

std::optional<GameCharacterSkinOverride> game_character_skin_override(const Document& shown, const Uuid& layer) {
  const auto* definition = shown.characters.containing(layer);
  if (!definition || definition->owner == layer) return std::nullopt;
  const auto* skin = find_game_character_skin(definition->game_export.skins, definition->game_export.active_skin);
  if (!skin) return std::nullopt;
  for (const auto& entry : skin->entries)
    if (entry.layer == layer && usable(shown, definition->owner, entry))
      return GameCharacterSkinOverride{definition->owner, skin->name, entry.drawing};
  return std::nullopt;
}

}  // namespace vecto::core
