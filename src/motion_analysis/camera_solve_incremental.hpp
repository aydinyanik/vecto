#pragma once
// Incremental reconstruction of the camera solver (spec 11.3 steps 1, 3-8): keyframe selection,
// model diagnosis over keyframe pairs, initialisation pair choice, five-point initialisation,
// triangulation with positive-depth / angle / reprojection checks, PnP registration with local and
// periodic global bundle adjustment, then registration of every frame and the final refinement.
#include "camera_bundle.hpp"
#include "camera_solve_geometry.hpp"
#include "camera_solve_model.hpp"
#include <functional>
#include <optional>
#include <stop_token>
#include <vector>

namespace vecto::motion_analysis {
inline constexpr double kInlierPx = 4;          // reprojection gate of a usable observation, source px
inline constexpr double kInitAngle = 1.;        // degrees: initial pair triangulation
inline constexpr double kTriangulationAngle = 1.5;
// The registration gate (spec 11.5: a published camera is always supported): a frame's pose stands on at least
// kRegisterInliers observations within kInlierPx and on at least kRegisterSharePercent of its observations of
// reconstructed tracks. Registration, every re-check after an outlier rejection and the publication apply it.
inline constexpr std::size_t kRegisterInliers = core::kCameraSolveFrameInliers;
inline constexpr std::size_t kRegisterSharePercent = core::kCameraSolveFrameSharePercent;
struct FrameSupport final {
  std::size_t inliers{}, observed{}; // inliers within the gate / observations of reconstructed tracks
  [[nodiscard]] bool supported() const noexcept { return inliers >= kRegisterInliers && 100 * inliers >= kRegisterSharePercent * observed; }
};
[[nodiscard]] FrameSupport frame_support(const Reconstruction&, const SolveData&, std::uint32_t frame);
// Keyframes: frames whose views share at least half of the previous keyframe's tracks with enough
// image motion between them (bounded count, evenly thinned beyond `limit`).
[[nodiscard]] std::vector<std::uint32_t> select_keyframes(const SolveData&, std::size_t limit);
// Frames holding at least half the observations of their densest neighbour within 8 frames (and 20).
// Frame-to-frame tracks make every frame dense; with the learned front end (camera_track_matching.hpp)
// only its matched frames are: the frames between them hold just the tracked seeds.
[[nodiscard]] std::vector<bool> dense_frames(const SolveData&);
// The learned front end's layout: fewer than half of the observed frames dense.
[[nodiscard]] bool learned_layout(const SolveData&);
// The frames the main reconstruction grows over: `keyframes`. VECTO_CAMERA_SOLVE_KEYFRAMES=dense
// (diagnostics) grows over every dense (matched) frame of the learned layout instead, with the windowed
// adjustment (GrowOptions::windowed).
[[nodiscard]] std::vector<std::uint32_t> growth_frames(const SolveData&, const std::vector<std::uint32_t>& keyframes);
struct InitPair final {
  std::uint32_t a{}, b{};            // frames
  TwoView view;
  std::vector<std::uint32_t> tracks; // the correspondences' tracks (index-aligned with the two-view input)
  double score{};
};
// Model diagnosis over nearby keyframe pairs (GRIC essential vs homography, rotation-compensated
// parallax) and the best initialisation pair (overlap, coverage, inliers, parallax).
struct Diagnosis final {
  std::size_t pairs{}, essential_pairs{}, homography_pairs{};
  double parallax{};       // median parallax over the tested pairs, degrees
  double best_parallax{};  // largest pair parallax
  double transfer{};       // median homography transfer error over the pairs, px: the tracks' noise when nothing translates
  std::optional<InitPair> init;
};
[[nodiscard]] Diagnosis diagnose(const SolveData&, const SolveLens&, const std::vector<std::uint32_t>& keyframes, std::stop_token);
struct GrowOptions final {
  bool focal{}, k1{}, k2{};               // intrinsics released in the periodic global adjustments
  std::optional<double> focal_prior;
  double focal_prior_sigma{1.};
  std::size_t keyframe_limit{100000};     // stop after registering this many keyframes (focal candidates)
  // Growth over every matched frame of the learned front end (`keyframes` then holds all of them): a
  // windowed local adjustment (kGrowthWindow nearest registered frames free, the next kGrowthFixed fixed,
  // the rest left out, so its cost does not grow with the model) and a global adjustment whenever the
  // model grew by max(6 frames, 10 %). Otherwise: keyframe growth with a global adjustment every 6.
  bool windowed{};
  unsigned threads{1};                    // Ceres threads of the global adjustments
  bool second_start{};                    // registrations also try the neighbour's pose (learned layout)
};
inline constexpr std::size_t kGrowthWindow = 8, kGrowthFixed = 12;
// Where windowed growth stalls, frames seeing fewer landmarks than this leave its model (the chunk fallback
// then starts on well-supported frames).
inline constexpr std::size_t kWeakFrameLandmarks = 4 * kRegisterInliers;
inline constexpr std::size_t kGrowthStallFrames = 6;  // growth stalled: at least this many frames left unregistered
// A frame failing registration is tried again, after the model grew, at most this many times.
inline constexpr std::uint32_t kRegisterRetries = 3;
// Builds the keyframe reconstruction from `init`; false when initialisation fails.
[[nodiscard]] bool reconstruct_keyframes(Reconstruction&, const SolveData&, const std::vector<std::uint32_t>& keyframes,
                                         const InitPair&, const GrowOptions&, std::stop_token);
// Triangulates every track without a landmark from its registered inlier observations.
std::size_t triangulate_tracks(Reconstruction&, const SolveData&, double min_angle);
// Marks observations beyond the gate as outliers and invalidates landmarks left with fewer than two
// inliers or behind a camera; returns the observations newly rejected.
std::size_t reject_outliers(Reconstruction&, const SolveData&, double gate_px);
// After the lens changed (k1/k2 released, the focal length moved): observations rejected under the
// previous lens are re-evaluated and those within the gate become inliers again, and tracks without a
// landmark are triangulated again from all their observations on registered frames (review M2: the
// periphery rejected while k1 was locked at 0 carries the distortion signal). Returns the
// observations re-admitted; callers run reject_outliers and an adjustment next.
std::size_t readmit_observations(Reconstruction&, const SolveData&, double gate_px, double min_angle);
// Registers every unregistered frame against the landmarks (PnP, then a robust pose adjustment);
// `lanes` independent frames at a time on the shared pool. `second_start` (the learned layout): the
// nearest registered frame's pose fitted to every landmark is tried as well, and the start fitting
// more inliers wins (on a distant, nearly flat scene the PnP pose can sit where few landmarks fit).
void register_frames(Reconstruction&, const SolveData&, unsigned lanes, std::stop_token, bool second_start = false);
// The registration gate after an outlier rejection (and on Refine's warm cameras): every registered frame below
// it except the gauge cameras is un-registered, its observations get their chance again, and it is registered
// anew (robust PnP against the current landmarks, from its nearest registered neighbour), then the outliers are
// rejected under the new poses. Frames that do not pass stay unregistered (never published). `stage` names the
// step for the trace (VECTO_CAMERA_SOLVE_TRACE).
struct Regate final { std::size_t dropped{}, registered{}; };
Regate regate_frames(Reconstruction&, const SolveData&, unsigned lanes, std::stop_token, const char* stage, bool trace,
                     bool second_start = false);
// Every registered frame and landmark adjusted together, intrinsics per `options`.
BundleReport refine_all(Reconstruction&, const SolveData&, const BundleOptions& intrinsics, int iterations, std::stop_token,
                        unsigned threads = 1);
} // namespace vecto::motion_analysis
