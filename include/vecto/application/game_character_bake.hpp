#pragma once
// GAME-040: the full export report (docs/plans/game-character-runtime/export-classification.md)
// and the export's bake passes. The classification helpers are document-only and give the rows
// the planner did not give before (animation layers, clips, footage and Attach constraints,
// footage, 3D content). The bake passes run on copies inside the export snapshot, never on the
// user's document: animation layers merged into every Action (Merge Down), retargeted clips
// played through their Retarget Map into new Actions, and constraint tags the runtime does not
// run (Track, Stabilize, Landmark, Attach) sampled per Action frame into node tracks (Bake
// Transforms). Each baked row states its largest difference from Vecto (`GameCharacterRow::drift`).
#include "vecto/application/game_character_export.hpp"
#include "vecto/core/object_constraint_settings.hpp"

#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <unordered_set>

namespace vecto::core {
class Document;
struct ConstraintTag;
struct AnimationTrack;
}  // namespace vecto::core

namespace vecto::application {

// Constraint kinds the runtime does not run; the export samples them into node tracks.
[[nodiscard]] bool game_character_baked_tag_kind(core::ObjectConstraintKind) noexcept;

// The status and reason of a constraint tag that the export bakes, or empty when the tag is
// compiled for the runtime: a Track, Stabilize, Landmark or Attach tag, and every other tag of
// the same object (Bake Transforms bakes an object's tags together). Refused when a chain moves
// the object, because its keys would fight the chain.
struct GameCharacterVerdict final {
  GameCharacterStatus status{GameCharacterStatus::baked};
  std::string feature;
  std::string reason;
};
[[nodiscard]] std::optional<GameCharacterVerdict> game_character_baked_tag(const core::Document&,
                                                                            const core::Uuid& owner,
                                                                            const core::ConstraintTag&);
// The enabled tags the export bakes on `owner` (empty: none).
[[nodiscard]] std::vector<core::Uuid> game_character_baked_tags(const core::Document&, const core::Uuid& owner);
// True when the track keys a member of a tag the export bakes: the bake consumes it.
[[nodiscard]] bool game_character_baked_tag_track(const core::Document&, const core::AnimationTrack&);

// The row of an object the planner would otherwise render as a cutout, when it is not part of
// a game character: video footage, glTF and Gaussian Splat references.
[[nodiscard]] std::optional<GameCharacterVerdict> game_character_object_row(const core::Document&, const core::Uuid&);
// Why a keyed object that is not a node refuses its Action, for objects other than cutouts
// (Fields); empty for a cutout.
[[nodiscard]] std::string game_character_keyed_owner_problem(const core::Document&, const core::Uuid& owner);

// Rows of the animation that plays on the character outside its Actions' keys: each animation
// layer over it (Baked: merged into every Action), each retargeted clip onto it (Baked: a new
// Action) and each other clip placing one of its Actions (Not in output: the game's mixer
// places Actions).
void plan_game_character_animation_rows(const core::Document&, const core::Uuid& root,
                                        const std::unordered_set<std::string>& subtree,
                                        const std::set<std::string>& excluded, GameCharacterPlan&);
// The retargeted clips onto the character that are not excluded, in clip order.
[[nodiscard]] std::vector<core::Uuid> game_character_retargeted_clips(const core::Document&,
                                                                      const std::unordered_set<std::string>& subtree);
// The enabled animation layers that move an object of the character.
[[nodiscard]] std::vector<core::Uuid> game_character_layers(const core::Document&,
                                                            const std::unordered_set<std::string>& subtree);

// Worker thread, export only: runs the bake passes the plan's rows ask for on copies of the
// snapshot's document, stores the baked Actions in `snapshot.baked` and turns the baked tags off
// in `snapshot.rest` (the rest pose and the runtime check then play what the file holds). Returns
// the plan made again with the baked Actions, the rows of `plan` kept, each baked row carrying its
// measured drift. A pass that fails refuses its row with the reason.
[[nodiscard]] GameCharacterPlan bake_game_character(GameCharacterSnapshot&, GameCharacterPlan plan,
                                                    std::stop_token = {});

}  // namespace vecto::application
