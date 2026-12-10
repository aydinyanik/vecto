#pragma once
// GAME-012: Bone In Front in a Game Character export (docs/plans/game-character-runtime.md,
// GAME-012; runtime/spec/format.md, "In Front order").
//
// A Mesh binding stacks its artwork by depth: each pin takes its Bone's In Front, the pins'
// values blend along the mesh, and a tie-break draws limbs and the outer side of a crease
// over what they fold onto (the Puppet plan). Vecto draws a warped raster's triangles lowest
// depth first. The export stores each Live Mesh render mesh's triangles in the order Vecto
// stacks them at rest, with the same code (runtime/solver, puppet_order.hpp); a keyed In
// Front is an `in_front` track from which the runtime stacks again whenever a value changes.
// The conformance reference adds, per pose, the order that Vecto's own Puppet plan for that
// pose gives each Live Mesh render mesh, which the runtime must reproduce exactly.
//
// Weighted bindings and cutouts: In Front changes nothing Vecto draws there (only a Mesh
// binding stacks by depth), so the track is exported and their triangles keep their order.
#include "vecto/application/game_character_export.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace vecto::core {
class Document;
struct EvaluatedScene;
}  // namespace vecto::core

namespace vecto::application {

// The order Vecto stacks `mesh`'s triangles in by `depth` (binding space, at the mesh's rest
// points): triangle indices, lowest depth first; the stored order when the depths agree to
// within 1e-6.
[[nodiscard]] std::vector<std::uint32_t> game_character_triangle_order(const GameCharacterMesh& mesh,
                                                                       const std::function<double(core::Point)>& depth);

// Reorders `mesh.triangles` into game_character_triangle_order (the static order at rest).
void stack_game_character_mesh(GameCharacterMesh& mesh, const std::function<double(core::Point)>& depth);

// Conformance reference: the pose's "order" member: the In Front of each SOLV bone in
// `sampled` (the document of that pose) and one row per mesh slot: for a Live Mesh render
// mesh the order the Puppet plan `scene` published for its binding gives, otherwise none.
// Leaves the pose without it when the character has no Live Mesh render mesh. Throws
// std::runtime_error when a binding or a Bone cannot be read.
void add_game_character_order_reference(const core::Document& sampled, const core::EvaluatedScene& scene,
                                        const GameCharacterPlan&, const GameCharacterAtlas&,
                                        vecto_runtime::tools::ReferencePose&);

}  // namespace vecto::application
