#pragma once
// Bounded bundle adjustment of the camera solver (Ceres; motion-tracking.md 11.3, 11.4). Rotations on
// the unit-quaternion manifold, robust (Huber, on the raw pixel residual) residuals against the
// original distorted observations through the shared Brown lens, explicit gauge (the reference camera
// fixed, the second gauge camera's translation norm fixed), focal length as focal / image diagonal for
// conditioning. Single-threaded unless `threads` asks for more: extra Ceres threads are leased from
// the shared CPU budget (PlaybackCache::reserve_cpus) for the solve's lifetime.
#include "camera_solve_model.hpp"
#include <Eigen/Core>
#include <optional>
#include <stop_token>
#include <vector>

namespace vecto::motion_analysis {
struct BundleOptions final {
  std::vector<std::uint32_t> frames;       // registered cameras optimised
  std::vector<std::uint32_t> fixed_frames; // registered cameras held constant (their observations still constrain points)
  bool points{true};                       // optimise the landmarks (false: poses only)
  bool focal{}, k1{}, k2{};                // release the focal length / k1 / k2
  std::optional<double> focal_prior;       // px; log-normal with focal_prior_sigma
  double focal_prior_sigma{1.};
  double k1_prior_sigma{.25}, k2_prior_sigma{.1};
  bool robust{true};
  double loss_scale{1.5};                  // px, on the raw residual (manual tracks weigh more, same threshold)
  int iterations{50};
  bool covariance{};                       // the released intrinsics' conditional covariance (a degeneracy guard)
  // Ceres threads wanted (1 + extra); the extra ones are leased from the shared CPU budget, and the
  // adjustment uses exactly the leased count + 1 (the calling lane).
  unsigned threads{1};
};
struct BundleReport final {
  bool usable{};
  int iterations{};
  unsigned threads{1};                     // Ceres threads actually used (leased + the calling lane)
  double initial_cost{}, final_cost{};
  std::size_t residuals{}, parameters{};
  double rms{};                            // raw residual RMS of the adjusted observations, px
  // Released intrinsics (focal px, k1, k2) conditional covariance: Gauss-Newton curvature at the
  // solution scaled by the residual variance, priors added as information. It treats observations as
  // independent (it is not an uncertainty of the lens: see lens_jackknife); rows/cols follow
  // (focal, k1, k2) and are zero for a locked parameter.
  std::optional<Eigen::Matrix3d> covariance;
};
[[nodiscard]] BundleReport bundle_adjust(Reconstruction&, const SolveData&, const BundleOptions&, std::stop_token);
// Pose-only refinement of `pose` (frame `frame`'s, starting value given) against the fixed landmarks and
// intrinsics of `rec` (robust); returns the inlier count over all of the frame's landmarks. `fit` (the PnP
// inliers' observations) limits the observations the pose is fitted to; none: every landmark observation.
// Reads `rec` only, so frames refine in parallel.
std::size_t refine_pose(const Reconstruction& rec, const SolveData&, std::uint32_t frame, SolvePose& pose, double inlier_px,
                        const std::vector<std::uint32_t>* fit = nullptr);
} // namespace vecto::motion_analysis
