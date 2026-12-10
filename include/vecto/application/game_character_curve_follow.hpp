#pragma once
// GAME-014: Curve Follow Rig Bindings in a Game Character export, Live (docs/plans/
// game-character-runtime.md, GAME-014; runtime/spec/format.md, "CFOL" and "Curve Follow").
//
// A Curve Follow binding exports its route as Vecto captured it at Bind (each Bone's pivot,
// axis angle and length in the binding space), where each Bone's pivot sits in its node and the
// binding space in the character's nodes. Each part it moves is drawn as a mesh attachment
// without weights: a grid over its trimmed atlas image at the densest Weighted spacing, whose
// render vertices carry their rest point in the binding space. The runtime builds the route's
// spine from the posed Bones and maps every render vertex with the shared solver code
// (runtime/solver, rig_curve_follow.hpp): the spine, joint curves and width response Vecto's
// Rig Binding runs. The conformance reference maps the same rest points with Vecto's own
// mapping (map_rig_binding) and records the outline Vecto draws.
//
// Refused: a binding whose Bones are outside the character, captured in another pose than rest,
// or scaled unevenly against the Bones. Keyed widths, Influence or joint shapes refuse their
// Action (the planner's rule for keyed objects outside the nodes and channels it exports).
#include "vecto/application/game_character_export.hpp"

#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core {
struct EvaluatedScene;
}  // namespace vecto::core

namespace vecto::application {

// Planner step for one Curve Follow binding (`row` is its report row; `reached` the plan parts
// it deforms; `nodes` the plan node of each node id): sets the row Live or Refused and, when it
// exports, appends a GameCharacterBinding with curve_follow set.
void plan_game_character_curve_follow(const core::Document&, GameCharacterPlan&, const core::Uuid& binding,
                                      const std::vector<std::size_t>& reached,
                                      const std::map<std::string, std::size_t>& nodes, GameCharacterRow& row);

// After the atlas: the route data of plan binding `binding` (a curve_follow one) and the render
// mesh of each part it moves. `rest_scene` is evaluated on first need and shared.
void build_game_character_curve_follow(GameCharacterSnapshot&, GameCharacterPlan&, GameCharacterAtlas&,
                                       std::size_t binding, std::optional<core::EvaluatedScene>& rest_scene,
                                       std::stop_token);

// The written JSON form with its "curve_follow" member when the character has Curve Follow
// bindings (through the runtime tool library's canonical writer); unchanged otherwise. Throws
// std::runtime_error when the runtime cannot read the form.
[[nodiscard]] std::string add_game_character_curve_follow_json(std::string json, const GameCharacterPlan&,
                                                               const GameCharacterAtlas&);

}  // namespace vecto::application
