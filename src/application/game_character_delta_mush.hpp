#pragma once
// GAME-014: a Weighted Rig Binding with Delta Mush in a Game Character export, converted to
// pose-driven corrections (game_character_corrections.cpp). The runtime has no Delta Mush, so
// the corrections fit takes its truth from Vecto: at each pose the fit samples (Action frames,
// joint sweeps, random poses), the route is posed from the runtime's node frames in the
// binding space and Vecto's own Weighted mapping with Delta Mush (prepare_rig_binding,
// map_rig_binding) moves every render vertex's rest point. The fitted weights and shapes then
// follow that truth, and the drift is measured against it.
#include "game_character_fit_weights.hpp"
#include "vecto/application/game_character_export.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace vecto::application::corrections {

// Fills `vertices` (per fitted mesh, per vertex, in character space) with the truth at `pose`.
using Truth = std::function<void(const PoseSample& pose, std::span<const FitMesh> meshes,
                                 std::vector<std::vector<Point2>>& vertices)>;

struct DeltaMushSource final {
  std::vector<std::uint32_t> meshes;  // the mesh records (MESH table 0) the binding moves
  std::vector<std::uint32_t> bones;   // the nodes of its Bones
  Truth truth;
};

// The source of plan binding `binding` (Weighted with Delta Mush) in `data`, the exported form.
// Throws std::runtime_error when the binding cannot be placed or posed.
[[nodiscard]] DeltaMushSource delta_mush_source(const core::Document& rest, const GameCharacterPlan&,
                                                const GameCharacterAtlas&, const vecto_runtime::tools::CharacterData&,
                                                std::size_t binding);

}  // namespace vecto::application::corrections
