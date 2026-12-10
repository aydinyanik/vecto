#pragma once
// GAME-032: Skins in a Game Character export (docs/features/game-character-export.md, "Skins";
// runtime/spec/format.md section 22). Each Skin of the defined character becomes a SKNS skin
// naming, for each of its Drawing Layers that exports as a sequence attachment, the frame (cel)
// it shows; Active Skin's base value is the setup skin, and its keys inside an Action become
// the Action's Active Skin track. The file names every sequence frame after its drawing, so
// game code can show any drawing with set_attachment, also one that is in no Skin.
#include "vecto/core/document_value_types.hpp"

#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
class Document;
struct AnimationSource;
struct AnimationTrack;
}  // namespace vecto::core

namespace vecto::application {

struct GameCharacterPlan;
struct GameCharacterAction;
struct GameCharacterAtlas;

// One Active Skin key of an Action: Action-local frame, and the Skin (empty: None).
struct GameCharacterSkinKey final {
  double frame{};
  core::Uuid skin;
};
struct GameCharacterSkinTrack final {
  core::Uuid action;
  std::vector<GameCharacterSkinKey> keys;
};
// A Skin as exported: per listed sequence, the index into GameCharacterPlan::sequences and the cel.
struct GameCharacterSkinPlan final {
  core::Uuid id;
  std::string name;
  bool setup{};
  std::vector<std::pair<std::size_t, std::size_t>> entries;
};
struct GameCharacterSkins final {
  std::vector<GameCharacterSkinPlan> skins;  // the Skins exported (a Skin row left out is not)
  std::vector<GameCharacterSkinTrack> tracks;
  // Per GameCharacterPlan::sequences entry, the name of each cel (its drawing's name; "Drawing n"
  // when it has none, numbered when repeated in a layer no Skin lists).
  std::vector<std::vector<std::string>> frame_names;
};

// Planner::convert_track: nullopt when `track` is not the root's Active Skin; otherwise the
// refusal (a plain sentence) or empty once the keys are recorded as the Action's track.
[[nodiscard]] std::optional<std::string> convert_game_character_skin_track(const core::Document&, GameCharacterPlan&,
                                                                           const core::AnimationTrack&,
                                                                           const core::AnimationSource&,
                                                                           const GameCharacterAction&);
// Planner::run, after the Drawing Layers: the Skins and their report rows ("Skin" Live, and the
// Skins each Drawing Layer row is in); a drawing name used twice in a layer a Skin lists is
// Refused, since game code names drawings.
void plan_game_character_skins(const core::Document&, GameCharacterPlan&, const std::set<std::string>& excluded);
// Writer (write_game_character_json): the "skins" member, the frame names and each Action's
// Active Skin track, through the runtime tool library. Unchanged without Skins.
[[nodiscard]] std::string add_game_character_skins_json(std::string json, const GameCharacterPlan&,
                                                        const GameCharacterAtlas&);

}  // namespace vecto::application
