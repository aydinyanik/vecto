#pragma once
// GAME-032: Skins of a defined character (docs/features/game-character-export.md, "Skins";
// owner decision D11 rule 1). A Slot is a Drawing Layer inside the character; its keyable
// Show drawing is its current state. A Skin records, by id, the drawing some of the character's
// Drawing Layers show; Active Skin (keyable, Step) picks the Skin Vecto shows and the game starts
// with, and overrides each listed layer's Show drawing while it is set. Skins are structure
// (saved, undoable, never keyed, D5); only Active Skin is keyed.
#include "vecto/core/document_value_types.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

inline constexpr std::size_t kGameCharacterMaximumSkins = 256;
inline constexpr std::size_t kGameCharacterMaximumSkinNameBytes = 128;
// Active Skin's property address on the defined character's root (optional reference: a Skin
// id, or empty for None).
inline constexpr std::string_view kGameCharacterActiveSkin = "game.active_skin";

// One Drawing Layer of a Skin and the drawing (one of the layer's children) it shows.
struct GameCharacterSkinEntry final {
  Uuid layer;
  Uuid drawing;
  friend bool operator==(const GameCharacterSkinEntry&, const GameCharacterSkinEntry&) = default;
};

struct GameCharacterSkin final {
  Uuid id;
  std::string name;
  std::vector<GameCharacterSkinEntry> entries;  // at most one per layer
  friend bool operator==(const GameCharacterSkin&, const GameCharacterSkin&) = default;
};

// The Skin with `id`, or nullptr.
[[nodiscard]] inline const GameCharacterSkin* find_game_character_skin(const std::vector<GameCharacterSkin>& skins,
                                                                       const Uuid& id) noexcept {
  if (id.empty()) return nullptr;
  const auto found = std::ranges::find(skins, id, &GameCharacterSkin::id);
  return found == skins.end() ? nullptr : &*found;
}

// Ids are set and unique, names are 1 to 128 bytes and unique, each Skin names a layer at most
// once with a drawing, and Active Skin is empty or one of the Skins. Whether the layers and
// drawings exist is not checked here: a Skin keeps its pairs through hierarchy edits, and pairs
// whose layer or drawing is gone (or moved) are skipped where Skins apply.
[[nodiscard]] inline bool valid_game_character_skins(const std::vector<GameCharacterSkin>& skins,
                                                     const Uuid& active) noexcept {
  if (skins.size() > kGameCharacterMaximumSkins) return false;
  for (std::size_t i = 0; i < skins.size(); ++i) {
    const auto& skin = skins[i];
    if (skin.id.empty() || skin.name.empty() || skin.name.size() > kGameCharacterMaximumSkinNameBytes) return false;
    for (std::size_t j = 0; j < i; ++j)
      if (skins[j].id == skin.id || skins[j].name == skin.name) return false;
    for (std::size_t e = 0; e < skin.entries.size(); ++e) {
      if (skin.entries[e].layer.empty() || skin.entries[e].drawing.empty()) return false;
      for (std::size_t f = 0; f < e; ++f)
        if (skin.entries[f].layer == skin.entries[e].layer) return false;
    }
  }
  return active.empty() || find_game_character_skin(skins, active) != nullptr;
}

}  // namespace vecto::core
