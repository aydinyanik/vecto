#pragma once

// GAME-061: characters built in code for the benchmark rows that no sample matches in
// size (docs/plans/game-character-runtime.md, section 8). Every value is computed from
// fixed formulas, so each build gives the same bytes.

#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <vector>

namespace vecto_runtime::bench {

struct SyntheticOptions {
  // 40 nodes, 60 tracks in the action "walk", two IK Chains and one Spring Chain, 20
  // region slots.
  bool corrections = false;  // adds a 1,500-vertex mesh: four weights each, six correction sets
  std::uint32_t extra_actions = 0;  // copies of "walk" under other names (file size only)
  bool constraints = true;  // false: no IK Chain and no Spring Chain (sub-timing)
  bool slots = true;        // false: no region slots (sub-timing)
};

inline SyntheticOptions synthetic_options(bool corrections, std::uint32_t extra_actions) {
  SyntheticOptions options;
  options.corrections = corrections;
  options.extra_actions = extra_actions;
  return options;
}

tools::CharacterData make_synthetic(const SyntheticOptions& options);

// The binary file of make_synthetic(options).
std::vector<std::uint8_t> synthetic_bytes(const SyntheticOptions& options);

}  // namespace vecto_runtime::bench
