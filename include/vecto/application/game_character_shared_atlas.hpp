#pragma once
// GAME-044: Shared Atlas (docs/features/game-character-export.md "Shared Atlas"). Defined
// characters whose Game Export settings name the same Shared Atlas pack their pictures into
// one page set named after it, and export together.
#include "vecto/application/game_character_export.hpp"

#include <stop_token>
#include <vector>

namespace vecto::application {

// The character and its partners (snapshot.partners), each planned and rendered alone, then
// packed into one page set, identical pictures once; the first character's files carry the pages
// and its partners' files.
[[nodiscard]] GameCharacterExport export_shared_game_characters(GameCharacterSnapshot, std::stop_token = {});
// The defined characters other than `root` with `root`'s Shared Atlas name, in the order their
// roots were made.
[[nodiscard]] std::vector<core::Uuid> game_character_shared_atlas_partners(const core::Document&, const core::Uuid& root);
// plan_game_character's last step: the partners and their file names, and a Refused "Shared Atlas"
// row when a partner cannot export, has other atlas settings or the same file name.
void plan_game_character_shared_atlas(const core::Document&, GameCharacterPlan&);
// capture_game_character's last step: the partners' snapshots.
void capture_game_character_partners(const core::EditorServices&, GameCharacterSnapshot&);

}  // namespace vecto::application
