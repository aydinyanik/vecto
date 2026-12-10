#pragma once
// GAME-011: Mesh Rig Bindings in a Game Character export, as Live Mesh (docs/plans/
// game-character-runtime.md, GAME-011; runtime/spec/format.md, "SOLV" and "Live Mesh").
//
// A Mesh binding exports the meshes Vecto solved at rest (from the rest scene's published
// Puppet plan, so with the Stiffness Fields sampled at rest), the pin recipe its Bones
// place (rig_mesh_pins), each Bone's bind matrix and the binding space. Each part it moves
// is drawn as a mesh attachment without weights: a grid over its trimmed atlas image (the
// largest power of two texels within half the solve mesh's spacing, inside the Weighted
// mesh limits), whose render vertices carry their rest point in the binding space. The
// runtime poses the same pins, solves with the same solver code (runtime/solver) and maps
// every render vertex through the solved mesh. The conformance reference adds Vecto's bone
// maps and solved solve-mesh vertices per pose, compared bit for bit (decision D8).
//
// Refused: a Mesh binding whose Triangles, Expansion, Mesh mode, Engine or Refinement is
// keyed (each value needs its own mesh, factor or pass count), whose Stiffness Fields move,
// that has no captured artwork, or whose Bones are outside the character.
#include "vecto/application/game_character_export.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <functional>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core {
struct EvaluatedScene;
struct RigBindingPlan;
}  // namespace vecto::core

namespace vecto::application {

// Planner step for one Mesh binding (`row` is its report row; `reached` the plan parts it
// deforms; `nodes` the plan node of each node id): sets the row Live or Refused and, when it
// exports, appends a GameCharacterBinding with live_mesh set.
void plan_game_character_live_mesh(const core::Document&, GameCharacterPlan&, const core::Uuid& binding,
                                   const std::vector<std::size_t>& reached,
                                   const std::map<std::string, std::size_t>& nodes, GameCharacterRow& row);

// After the atlas: the solve data of plan binding `binding` (a live_mesh one) and the render
// mesh of each part it moves. `rest_scene` is evaluated on first need and shared.
void build_game_character_live_mesh(GameCharacterSnapshot&, GameCharacterPlan&, GameCharacterAtlas&,
                                    std::size_t binding, std::optional<core::EvaluatedScene>& rest_scene,
                                    std::stop_token);

// The render mesh of a part without weights at about `cell_units` grid spacing, its rest
// points in the binding space (`to_binding`: document world to the binding space), with its
// rest outline. Empty (no triangles) when the part draws nothing. `detail` (GAME-013C) scales
// the smallest spacing, kGameCharacterMinimumSpacing texels, but never below one texel. Defined
// in game_character_mesh.cpp, next to the Weighted mesh it shares the grid with.
[[nodiscard]] GameCharacterMesh game_character_grid_mesh(const core::Document&, const core::EvaluatedScene& rest_scene,
                                                         const GameCharacterPlan&, const GameCharacterAtlas&,
                                                         std::size_t part, const core::AffineTransform& to_binding,
                                                         double cell_units, double detail = 1.0);

// Conformance reference: for a render mesh of a Live Mesh binding, Vecto's own mapping of a
// rest point of the binding space in `scene` (the Puppet plan it published, the binding's
// Influence applied); empty for a Weighted mesh.
[[nodiscard]] std::function<core::Point(core::Point)> game_character_live_map(const core::EvaluatedScene& scene,
                                                                             const GameCharacterPlan&,
                                                                             const GameCharacterMesh&,
                                                                             const core::RigBindingPlan& rig);

// Conformance reference: each Live Mesh binding's bone maps in `sampled` and the solve-mesh
// vertices Vecto's Mesh binding solves from them with the stored stiffness (pose member
// "solve"). Throws std::runtime_error when a binding cannot be evaluated.
void add_game_character_solve_reference(const core::Document& sampled, const GameCharacterPlan&,
                                        const GameCharacterAtlas&, vecto_runtime::tools::ReferencePose&);

// The written JSON form with its "solve" member when the character has Live Mesh bindings
// (through the runtime tool library's canonical writer); unchanged otherwise. Throws
// std::runtime_error when the runtime cannot read the form.
[[nodiscard]] std::string add_game_character_solve_json(std::string json, const GameCharacterPlan&,
                                                        const GameCharacterAtlas&);

}  // namespace vecto::application
