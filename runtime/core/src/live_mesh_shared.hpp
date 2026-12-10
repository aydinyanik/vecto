#pragma once

// GAME-011: the part of Live Mesh that every Instance of a Character shares: each solve
// mesh rebuilt from SOLV as the solver's PuppetMesh, its pin recipe, and its factored
// system, built once on first use.

#include "vecto_runtime/character.hpp"

#include "vecto/core/puppet_map_cache.hpp"  // GAME-061
#include "vecto/core/puppet_pose.hpp"

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace vecto_runtime {

struct LiveMeshShared {
  struct Mesh {
    std::once_flag once;
    std::shared_ptr<const vecto::core::PuppetMesh> mesh;
    // Null when the mesh cannot be factored: it then holds its rest pose (as in Vecto).
    std::shared_ptr<const vecto::core::PuppetSystem> system;
    std::vector<vecto::core::PuppetPinRecipe> pins;  // `bone` indexes the binding's bones
  };

  // GAME-061: per solved-mesh record (SOLV table 7), its render points located on the rest
  // solve mesh once (puppet_map_cache.hpp); filled when the record's solve mesh is prepared.
  std::unique_ptr<vecto::core::PuppetMapCache[]> point_maps;
  std::vector<double> influence_of;  // GAME-061: per solve mesh, its binding's Influence

  std::uint32_t count = 0;
  std::unique_ptr<Mesh[]> meshes;
  std::vector<std::uint32_t> binding_of;  // per solve mesh
  std::uint32_t largest_pins = 0;         // most pins of one mesh
  std::uint32_t largest_bones = 0;        // most bones of one binding

  // Solve mesh `index`, rebuilt and factored on its first use.
  const Mesh& prepared(const Character& character, std::uint32_t index);
};

// The shared state of a loaded character, or null when it has no solve mesh. Factors nothing.
std::shared_ptr<LiveMeshShared> make_live_mesh_shared(const Character& character);

}  // namespace vecto_runtime
