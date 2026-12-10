#pragma once
// GAME-032: Skins in a document (game_character_skin.hpp holds the records). A Slot is a
// Drawing Layer inside a defined character; a Skin names the drawing some of them show, and
// while Active Skin picks a Skin, each layer it lists shows that drawing whatever its own Show
// drawing says. Sampling applies this to the frame snapshot only: the layers' authored Show
// drawing, its keys and Active Skin's keys are never rewritten.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/game_character_skin.hpp"

#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

class Document;
struct CharacterDefinition;

// Sampling hook (sampled_document_at_frame): every defined character's active Skin sets the
// Show drawing of the layers it lists in `snapshot`. A pair whose layer is no Drawing Layer
// inside the character, or whose drawing is not one of the layer's drawings, is skipped. With
// `changed` (the frame's changed owners), a character root in it adds every layer its Skins list,
// so layers a Skin stops or starts setting are evaluated again.
void apply_game_character_skins(Document& snapshot, std::vector<Uuid>* changed = nullptr);

// The Drawing Layers inside the character defined on `owner`, in hierarchy order.
[[nodiscard]] std::vector<Uuid> game_character_drawing_layers(const Document&, const Uuid& owner);

// A Skin made from what `shown` (a sampled snapshot) shows: each of the character's Drawing
// Layers whose Show drawing picks a drawing, with that drawing. Layers on Follow Timing are
// left out. Empty when no layer picks one.
[[nodiscard]] std::vector<GameCharacterSkinEntry> game_character_skin_from_current(const Document& shown,
                                                                                   const Uuid& owner);

// "Hat: Helmet, Weapon: Sword": each pair of the Skin whose layer and drawing still exist.
[[nodiscard]] std::string game_character_skin_summary(const Document&, const GameCharacterSkin&);

// `base`, or `base` with the lowest number from 2 up ("Skin 2") that no Skin of `skins` uses.
[[nodiscard]] std::string unique_game_character_skin_name(const std::vector<GameCharacterSkin>& skins,
                                                          const std::string& base);

// The Skin that sets what `layer` shows in `shown` (a sampled snapshot): the active Skin of the
// character containing it, when that Skin lists the layer. Attributes disables the layer's Show
// drawing then and says why.
struct GameCharacterSkinOverride final {
  Uuid owner;  // the defined character's root
  std::string skin;  // the Skin's name
  Uuid drawing;
};
[[nodiscard]] std::optional<GameCharacterSkinOverride> game_character_skin_override(const Document& shown,
                                                                                    const Uuid& layer);

}  // namespace vecto::core
