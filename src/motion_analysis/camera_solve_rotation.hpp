#pragma once
// The rotation-only camera (spec 11.3: its own result, not a fallback inside the general solve):
// rotations and intrinsics only, features as unit directions. Keyframe rotations are chained from
// robust pairwise ray alignments, then adjusted together with the directions on their spheres.
#include "camera_bundle.hpp"
#include "camera_solve_model.hpp"
#include <stop_token>
#include <vector>

namespace vecto::motion_analysis {
struct RotationOptions final {
  bool focal{}, k1{};
  std::optional<double> focal_prior;
  double focal_prior_sigma{1.};
};
// False when fewer than two keyframes chain.
[[nodiscard]] bool reconstruct_rotation(Reconstruction&, const SolveData&, const std::vector<std::uint32_t>& keyframes,
                                        const RotationOptions&, std::stop_token);
// The largest rotation (degrees) between the reference camera and any registered camera.
[[nodiscard]] double rotation_span(const Reconstruction&) noexcept;
} // namespace vecto::motion_analysis
