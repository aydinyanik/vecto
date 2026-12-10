#pragma once
// GAME-010: Weighted Rig Bindings in a Game Character export (docs/plans/
// game-character-runtime.md, GAME-010; runtime/spec/format.md, "MESH" and "WGHT").
//
// A part moved by a Weighted Rig Binding is drawn as a mesh attachment: a grid over its
// trimmed atlas image, cut to the image's alpha. Its vertices sit in the part node's
// frame (the binding space of the file) and carry the binding's painted weights sampled
// at the vertex, at most four Bones each, with the Bones' and the binding's fixed
// Influence folded in. The runtime skins them with each Bone's posed frame.
//
// Mesh density: the grid spacing starts at the image's size and halves until linear
// interpolation between grid points reproduces every Bone's weight within
// kGameCharacterWeightTolerance at the cell centres, edge midpoints and triangle
// centroids, but not below kGameCharacterMinimumSpacing atlas texels nor beyond
// kGameCharacterMaximumCells cells along the image's longer side.
//
// What Vecto draws: a bound path goes through the advanced deformer path map
// (src/modifiers/advanced_deformer_path_map.inc, map_path), which subdivides every
// segment until the refitted cubic is within 0.01 units of the exact per-point mapping
// (tolerance_for in advanced_deformers.cpp); images and paint are warped by an adaptive
// mesh (warp_raster_item). So Vecto draws the per-point mapping whatever the anchor
// count; the game interpolates it between render vertices. The conformance check
// measures that difference on the drawn outlines and the binding row states it.
#include "vecto/application/game_character_export.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <set>
#include <stop_token>
#include <string>

namespace vecto::core {
struct EvaluatedScene;
}

namespace vecto::application {

inline constexpr double kGameCharacterWeightTolerance = 0.02;
inline constexpr std::uint32_t kGameCharacterMinimumSpacing = 4;
inline constexpr std::uint32_t kGameCharacterMaximumCells = 64;
// Smallest Live/Converted bound (px): the largest drawn-outline difference a binding row may
// have and stay Live is this or the character's Tolerance, whichever is larger (D12,
// game_character_outline_bound); beyond it the row is Converted and states the difference.
inline constexpr double kGameCharacterOutlineBound = 0.5;
[[nodiscard]] double game_character_outline_bound(const GameCharacterPlan&) noexcept;

// Planner step: the report row of every Rig Binding that reaches an exported part and, for
// each Weighted one that exports, a GameCharacterBinding. Mesh bindings go to Live Mesh
// (GAME-011), Curve Follow bindings to game_character_curve_follow.hpp (GAME-014); a Weighted
// binding with Delta Mush is Converted and fitted as corrections when exported (GAME-014).
void plan_game_character_bindings(const core::Document&, GameCharacterPlan&, const std::set<std::string>& excluded);

// After the atlas: the render mesh, weights, bind matrices and rest outline of each bound
// part, from the rest document. Refuses a binding captured in another pose than rest.
void build_game_character_meshes(GameCharacterSnapshot&, GameCharacterPlan&, GameCharacterAtlas&,
                                 std::stop_token = {});

// The mesh of a part, or null when the part is a region attachment.
[[nodiscard]] const GameCharacterMesh* game_character_mesh_of(const GameCharacterAtlas&, std::size_t part) noexcept;

// Conformance reference: the mesh slots (in rest draw order) and their rest outlines ...
void add_game_character_mesh_slots(const GameCharacterPlan&, const GameCharacterAtlas&,
                                   vecto_runtime::tools::Reference&);
// ... and, for one evaluated pose, Vecto's own Weighted mapping of every render vertex's
// rest point and the outline Vecto draws (the evaluated paths of `scene`), in character
// space. Mesh slots get no corners. Throws std::runtime_error when a binding cannot be
// evaluated.
void add_game_character_mesh_vertices(const core::Document& sampled, const core::EvaluatedScene& scene,
                                      const GameCharacterPlan&, const GameCharacterAtlas&,
                                      const core::AffineTransform& to_character, vecto_runtime::tools::ReferencePose&);

// After the conformance check: each Live Weighted binding row states the measured drawn-
// outline difference; beyond game_character_outline_bound the row becomes Converted.
void note_game_character_mesh_drift(GameCharacterPlan&, const GameCharacterConformance&);

}  // namespace vecto::application
