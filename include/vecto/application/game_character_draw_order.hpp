#pragma once
// GAME-035: Draw Order in the Game Character export (runtime/spec/format.md section 24). Every
// exported Group, Bone or part with a non-zero Draw Order or a Draw Order key in an Action becomes
// a DORD entry: its rest value and, per Action, a step track of whole numbers. The slots stay in
// Object Manager order (the atlas renders with Draw Order 0); the runtime moves them in every pose
// with the rule Vecto draws with (vecto/core/character_draw_order.hpp).
#include "vecto/application/game_character_export.hpp"
#include "vecto/core/animation.hpp"

#include <optional>
#include <set>
#include <string>

namespace vecto::core {
class Document;
}

namespace vecto_runtime::tools {
struct ReferencePose;
}

namespace vecto::application {

// The Draw Order keys of `track` (the `node.draw_order` address) as a track of its Action: true
// when the track is a Draw Order track; `problem` holds why it cannot be exported (empty when it
// can, or when it belongs to nothing the export writes).
bool convert_game_character_draw_order_track(const core::Document&, GameCharacterPlan&, const core::AnimationTrack&,
                                             const core::AnimationSource&, std::string& problem);
// After the Actions: adds the entries of objects with a rest Draw Order and the "Draw Order" row.
void finish_game_character_draw_order(const core::Document&, const core::Uuid& root,
                                      const std::set<std::string>& excluded, GameCharacterPlan&);

// Sets every Draw Order inside `root` to 0 (the atlas renders the slots in Object Manager order).
void reset_game_character_draw_order(core::Document&, const core::Uuid& root);

// The exported JSON with its "draw_order" entries and draw_order tracks, through the runtime tool
// library; unchanged when the plan has no entry, so other files keep their bytes.
[[nodiscard]] std::string add_game_character_draw_order_json(std::string json, const GameCharacterPlan&,
                                                             const GameCharacterAtlas&);

// Conformance: the slots in the order Vecto draws the parts in `document` (a pose of the
// character), as reference "slot_order"; nothing when the plan has no entry.
void add_game_character_slot_order(const core::Document& document, const GameCharacterPlan&,
                                   const GameCharacterAtlas&, vecto_runtime::tools::ReferencePose&);

}  // namespace vecto::application
