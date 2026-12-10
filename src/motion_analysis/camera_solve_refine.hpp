#pragma once
// Refine (TRACK-003 T3a-2; motion-tracking.md 11.3, 11.5 repair): a solve that starts from the
// accepted solution instead of a new initialisation. The accepted cameras, landmarks (or directions),
// lens and gauge seed the reconstruction; the final stage then registers the frames and triangulates
// the tracks it lacks, re-admits and re-optimises everything, so added and corrected tracks improve
// the solution while the solved world (and the scene frame placing it) stays the same.
#include "camera_solve_model.hpp"
#include <string>

namespace vecto::motion_analysis {
struct WarmStart final {
  bool applied{};             // enough of the accepted solution matches the problem (else: why not)
  bool focal{}, k1{}, k2{};   // lens parameters the accepted solve released (stay released)
  std::size_t cameras{}, points{};
  std::string reason;
};
// Seeds `rec` from `warm` (the lens only without a known lens); the gauge keeps the accepted
// reference camera (else the first seeded one) fixed and another camera's baseline length.
[[nodiscard]] WarmStart warm_start(Reconstruction& rec, const SolveData& data, const core::CameraSolveWarmStart& warm, bool known_lens);
} // namespace vecto::motion_analysis
