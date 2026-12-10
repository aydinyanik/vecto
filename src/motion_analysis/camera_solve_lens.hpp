#pragma once
// Lens decisions of the camera solver (TRACK-003; motion-tracking.md 11.4, 11.5): which intrinsics
// the tracks can determine (focal length, k1, k2), and how well. Observations along a track are
// correlated (one feature's tracker error and the model error persist from frame to frame), so the
// curvature covariance of a bundle adjustment (independent observations) is a conditional precision,
// not an uncertainty. The uncertainty here is a delete-a-group jackknife over whole tracks grouped
// by time (contiguous blocks of track midpoints): each replicate drops one block of tracks and
// re-adjusts warm-started, so the spread includes track correlation and the scene's variation over
// the range (review M1).
#include "camera_bundle.hpp"
#include <optional>
#include <stop_token>
#include <vector>

namespace vecto::motion_analysis {
struct LensPlan final {
  bool known{};                  // the tracker's known lens: nothing is estimated
  std::optional<double> prior;   // metadata focal length, px
  double prior_sigma{1.};        // log-normal width of the prior
  bool distortion{};             // Estimate Distortion: k1 (and k2) may be released
};
// Jackknife 1-sigma spread of the released intrinsics (zero for a locked one).
struct LensUncertainty final {
  bool ok{};                     // every replicate converged with enough tracks per group
  double focal{}, k1{}, k2{};    // px; unitless
  double correlation{};          // focal / k1
  std::uint32_t groups{};        // replicates (track blocks)
};
struct LensDecision final {
  bool focal_released{}, k1_released{}, k2_released{};
  bool focal_observable{true};
  bool coupled{};                // distortion matters (a significant likelihood gain) but cannot be separated from the focal length
  LensUncertainty uncertainty;
  double k1_gain{}, k2_gain{};   // likelihood-ratio statistics of releasing k1, then k2
  std::size_t readmitted{};      // observations re-admitted under the released lens
};
// Gates (spec 11.4) on the jackknife spread: a released focal length within 5 % (1 sigma), within
// 2.5 % with distortion released (the focal length / distortion trade-off is part of its spread), k1
// within 0.05; k2 is released only when it is significantly non-zero (|k2| >= 3 sigma) and keeps the
// focal and k1 gates.
inline constexpr double kFocalRelativeSigma = .05, kCoupledFocalSigma = .025, kK1Sigma = .05, kK2Significance = 3, kLensChi2 = 10.83;
// A released focal length must lie within this many sigmas of its prior (log-normal), or the prior is kept.
inline constexpr double kPriorSigmas = 3;
// A released distortion term this close to its bound (+-1 in bundle adjustment) is degenerate.
inline constexpr double kDistortionPinned = .95;
inline constexpr std::uint32_t kJackknifeGroups = 8;
// The release decision on the keyframe reconstruction (`frames`: its registered keyframes); leaves the
// chosen lens in `rec` (with the periphery re-admitted under it).
[[nodiscard]] LensDecision decide_lens(Reconstruction&, const SolveData&, const LensPlan&, const std::vector<std::uint32_t>& frames,
                                       unsigned lanes, std::stop_token);
// The jackknife spread of the intrinsics `model` releases, adjusting `frames` (and their landmarks)
// per replicate; `rec` is left unchanged. Replicates run on the shared pool (`lanes` > 1).
[[nodiscard]] LensUncertainty lens_jackknife(const Reconstruction&, const SolveData&, const BundleOptions& model,
                                             const std::vector<std::uint32_t>& frames, unsigned lanes, std::stop_token);
// Applies the gates to a (final) jackknife spread: `coupled` and `focal_observable` of `decision`.
void gate_lens(LensDecision& decision, const LensUncertainty&, double focal);
} // namespace vecto::motion_analysis
