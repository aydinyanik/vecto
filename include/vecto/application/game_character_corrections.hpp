#pragma once
// GAME-013: pose-driven corrections in a Game Character export (docs/plans/
// game-character-runtime.md sections 4.2 and GAME-013; runtime/spec/format.md, "CORR" and
// "Pose-driven corrections").
//
// The Game Character's Deformation setting decides what a Mesh Rig Binding (Live Mesh,
// game_character_live_mesh.hpp) writes: Live Mesh (the default, unchanged), Corrections
// (fitted skinning weights and correction shapes instead of the solve data) or Both. The fit
// runs inside the export, after the JSON form is written, entirely on the runtime's data:
// the runtime core's Live Mesh is the truth (Vecto's own Mesh solver, bit for bit on the same
// machine), and the drift stored in the file is measured by posing the written data in the
// runtime core with corrections, so the drift the file states is the drift the game shows.
//
// Procedure as built, per binding:
//  1. Drivers: each Bone of the binding turns against its parent node (rotation); a Bone whose
//     stretch an Action keys also gets a stretch driver. Each driver's range is the range the
//     Actions use, widened by a margin and clipped to the Bone's limit; a grid of 33 values
//     plus 0 spans it.
//  2. Poses: every Action frame (and the setup pose), a sweep of each driver over its grid with
//     the others at rest, and random poses within the ranges; constraints are off in the
//     sweeps and random poses, on in the Action frames.
//  3. Weights: up to four Bones per render vertex (game_character_fit_weights.cpp).
//  4. Shapes: at each grid value, the rest-space offset that makes the skinned vertex land on
//     the truth. A driver keeps shapes at some grid values (its samples); the worst grid value
//     becomes a sample until every sweep is within the Tolerance or the size budget is used.
//  5. Two-driver grids: when the random poses (every joint at once) still miss the aim, two
//     neighbouring joints that both bend the mesh (a Bone and its parent Bone, such as shoulder
//     and elbow) get a grid of both: the truth is sampled on a coarse grid of the two drivers,
//     the others at rest, and the offset the one-driver shapes leave is stored as a set of
//     both (bilinear, as the runtime blends it). Its worst grid point adds a sample line until
//     the grid is within the aim or the size budget is used.
//  6. Measure: the written data posed by the runtime with corrections against the truth, over
//     every Action frame, the sweeps, the random poses and the two-driver grids: the largest
//     and 95th-percentile distance per render vertex go into the file (CORR) and the report row.
// A binding that does not reach the Tolerance is still written: its row is Converted with the
// measured drift and a plain reason.
#include "vecto/application/game_character_export.hpp"

#include <cstddef>
#include <set>
#include <stop_token>
#include <string>

namespace vecto::application {

// Size budget of one binding's correction shapes and deltas in the file, in bytes.
inline constexpr std::size_t kGameCharacterCorrectionsBudget = 512 * 1024;

// Planner step after the bindings (plan.settings.deformation): with Corrections, a Live Mesh
// binding's row becomes "Mesh, Corrections" (Converted, fitted when exported); with Both, the
// binding keeps its Live Mesh row and gains a Corrections row (`excluded` may name it).
void plan_game_character_corrections(GameCharacterPlan&, const std::set<std::string>& excluded);

// The id of a binding's Corrections row under Deformation Both.
[[nodiscard]] std::string game_character_corrections_row_id(const core::Uuid& binding);

// After the JSON form is written: fits every binding with `corrections` set, measures it, and
// returns the JSON form with the fitted weights (WGHT), the CORR chunk and export_mode; with
// Corrections the bindings' solve data is removed from the form and from `atlas.solves`.
// Fills `atlas.corrections` and the rows' drift and reason. Unchanged without such bindings.
// Throws std::runtime_error("Export cancelled") when `stop` is requested.
// GAME-014: with `rest` (the rest document), every binding with `delta_mush` set is fitted as
// well, its truth being Vecto's Weighted mapping with Delta Mush (game_character_delta_mush.hpp).
[[nodiscard]] std::string fit_game_character_corrections(std::string json, GameCharacterPlan&, GameCharacterAtlas&,
                                                         const GameCharacterFitReport& progress,  // GAME-040
                                                         std::stop_token stop, const core::Document* rest = nullptr);

// The report's result line, "Corrections: largest drift 0.19 px (Upper Arm, frame 14 of
// walk); 95 % of points within 0.05 px.", or empty without corrections.
[[nodiscard]] std::string game_character_corrections_line(const GameCharacterAtlas&);

}  // namespace vecto::application
