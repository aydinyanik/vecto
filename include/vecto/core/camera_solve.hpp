#pragma once
// Camera solve results of a Motion Tracker (TRACK-003; docs/features/motion-tracking.md 5, 11.3-11.5,
// 12.1-12.3). The accepted solve is one immutable, revisioned snapshot shared by history, copies and
// evaluation (never copied per undo step): the solved intrinsics, one camera per solved source frame,
// one record per track (its landmark or direction, its residuals, its state), the scene frame that
// places the solve in the artboard's 3-D space, and the diagnostics the outcome rests on.
//
// Conventions (solver world): a camera maps a world point X to camera coordinates c = R X + t with
// x right, y down and z forward (the native camera's view space: positive-Z depth), where R is the
// unit quaternion `rotation` (w, x, y, z) and t = -R `center`. A camera coordinate projects to raw
// (distorted) source pixels through `lens` (tracking_lens.hpp: the shared Brown model; the ideal
// image is the pinhole image with the same focal length and principal point). The scene frame maps
// solver world to artboard space: A = scene_scale * X + scene_origin (no rotation; T3b alignment
// replaces it). Rotation-only results store unit directions instead of landmark positions; their
// camera centres are all zero.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/tracking_lens.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {
struct MotionTrackerIntent;
struct TrackingExclusion;
struct TrackSamples;

// Auto: model diagnosis decides between a camera with depth and a rotation-only camera.
// Rotation-only: forced (tripod / nodal footage). Refine (spec 11.3, 11.5 repair): starts from the
// accepted solution (its cameras, landmarks, lens and gauge) instead of a new initialisation, adds
// the tracks and frames it lacks and re-optimises; the scene frame is kept.
enum class CameraSolveMode : std::uint8_t { automatic, rotation_only, refine };
// spec 11.5: the honest result of a solve.
enum class CameraSolveOutcome : std::uint8_t { camera_and_depth, rotation_only, insufficient, ambiguous };
[[nodiscard]] std::string_view camera_solve_mode_name(CameraSolveMode) noexcept;
[[nodiscard]] std::optional<CameraSolveMode> camera_solve_mode_of_name(std::string_view) noexcept;
[[nodiscard]] std::string_view camera_solve_mode_label(CameraSolveMode) noexcept;
[[nodiscard]] std::string_view camera_solve_outcome_name(CameraSolveOutcome) noexcept;
[[nodiscard]] std::optional<CameraSolveOutcome> camera_solve_outcome_of_name(std::string_view) noexcept;
// "Camera and depth recovered", "Rotation-only camera: depth unavailable", ...
[[nodiscard]] std::string_view camera_solve_outcome_label(CameraSolveOutcome) noexcept;

// Job settings of Camera Track / Solve (structural inputs of a background job, one per shot: never
// animated; editing them changes the next solve, not the accepted one).
inline constexpr int kCameraSolveFeaturesMin = 50, kCameraSolveFeaturesMax = 1000, kCameraSolveFeaturesDefault = 300;
struct CameraSolveSettings final {
  CameraSolveMode mode{CameraSolveMode::automatic};
  int features{kCameraSolveFeaturesDefault}; // automatic features kept per frame
  bool estimate_distortion{true}; // release k1 where coverage and parallax support it
  friend bool operator==(const CameraSolveSettings&, const CameraSolveSettings&) = default;
};
[[nodiscard]] bool valid_camera_solve_settings(const CameraSolveSettings&) noexcept;

// One solved source frame (the tracker's stream time base).
struct SolvedCamera final {
  std::int64_t pts{};
  std::array<double, 4> rotation{1, 0, 0, 0}; // world -> camera, unit quaternion (w, x, y, z)
  std::array<double, 3> center{};             // camera centre, solver world
  float error{};                              // RMS reprojection error of its observations, source px
  std::uint32_t observations{};               // observations the solve used on this frame
  float coverage{};                           // share of a 4 x 4 image grid holding them, 0..1
  friend bool operator==(const SolvedCamera&, const SolvedCamera&) = default;
};
// A track's part in the solve.
// landmark: a triangulated 3-D point; direction: a rotation-only solve's unit direction;
// rejected: too little support, angle or consistency to reconstruct; erratic: the pre-solve
// consensus check found it inconsistent with the scene's rigid motion; unused: not part of the solve
// (a surface track, or no valid samples in the solved range).
enum class SolvedTrackState : std::uint8_t { landmark, direction, rejected, erratic, unused };
[[nodiscard]] std::string_view solved_track_state_name(SolvedTrackState) noexcept;
[[nodiscard]] std::optional<SolvedTrackState> solved_track_state_of_name(std::string_view) noexcept;
// One observation's reprojection error: the source frame (index into CameraSolve::cameras) and px, and the
// observed position the solve read (raw source px; the residual runs from it to the reprojected landmark, so
// the residual overlay shows exactly what the solve fitted, whatever was edited since). An observation the
// solve rejected as an outlier keeps its error with `inlier` false.
struct SolvedObservation final {
  std::uint32_t camera{};
  float error{};
  std::array<float, 2> observed{};
  bool inlier{true};
  friend bool operator==(const SolvedObservation&, const SolvedObservation&) = default;
};
struct SolvedTrack final {
  Uuid track;
  SolvedTrackState state{SolvedTrackState::unused};
  std::array<double, 3> position{}; // landmark (solver world) or unit direction
  float error{}, max_error{};       // RMS / largest inlier reprojection error, source px
  bool manual{};                    // a manual track (weighted higher than automatic ones)
  std::vector<SolvedObservation> observations; // the frames it was observed on in the solved range
  friend bool operator==(const SolvedTrack&, const SolvedTrack&) = default;
};
// The observability evidence the outcome rests on (spec 11.5).
struct CameraSolveDiagnostics final {
  double rms{}, median{}, p95{};          // inlier reprojection error, source px
  std::uint32_t frames{}, solved_frames{}; // frames in the range / with a camera
  std::uint32_t tracks{}, landmarks{}, erratic{}, rejected{};
  std::uint64_t observations{}, inliers{};
  double coverage_mean{}, coverage_min{};  // per solved frame (4 x 4 grid share)
  double angle_median{}, angle_p10{};      // largest triangulation angle per landmark, degrees
  double parallax{};                       // rotation-compensated parallax evidence, degrees (median over frame pairs)
  // 1-sigma uncertainty (px; unitless) of the reported lens, for what was released: a delete-a-group
  // jackknife over time-ordered blocks of whole tracks (track-correlated errors and the scene's
  // variation over the range included), `uncertainty_groups` replicates; 0 groups: not estimated.
  double focal_sigma{}, k1_sigma{}, k2_sigma{};
  double focal_k1_correlation{};
  std::uint32_t uncertainty_groups{};
  bool focal_released{}, k1_released{}, k2_released{}; // estimated (else locked at 0, the prior or the known value)
  std::uint64_t readmitted{};              // observations re-admitted after the lens was released
  // The spatial residual check (spec 11.5) over the reconstructed tracks' observations in the frame's
  // centre (raw radius under a third of the half diagonal) and at its edges (beyond two thirds): the
  // share within the inlier gate and the inliers' RMS, px. An unmodelled distortion leaves the edges
  // much worse. Negative: too few observations there.
  double centre_inliers{-1}, edge_inliers{-1}, centre_rms{-1}, edge_rms{-1};
  int iterations{};                        // bundle adjustment iterations (all rounds)
  double seconds{};                        // solve time (excludes decoding and tracking)
  bool refined{};                          // Refine started from the accepted solution (else a new initialisation)
  // Rolling shutter / in-camera stabilization (spec 12.4; diagnostic only, never absorbed): the
  // residuals' regression on image speed times the row (axis 1) or column (axis 0) position, as the
  // readout time across the frame in frames (signed) with its block-jackknife sigma, and the share of
  // the residual variance it explains; the frame-to-frame jitter of each frame's radial scale (a
  // per-frame focal change) relative to its noise. `suspected` with the affected cameras (indices
  // into CameraSolve::cameras, -1 none).
  double readout{}, readout_sigma{}, readout_share{};
  std::uint8_t readout_axis{1};
  double scale_jitter{};                   // ratio to the jitter the residual noise explains (1: none)
  bool suspected{};
  std::int32_t suspect_first{-1}, suspect_last{-1};
  friend bool operator==(const CameraSolveDiagnostics&, const CameraSolveDiagnostics&) = default;
};
struct CameraSolve final {
  std::uint64_t revision{};     // increases with every accepted solve of the tracker
  std::uint64_t inputs{};       // camera_solve_inputs_digest of the tracks and settings it solved
  CameraSolveOutcome outcome{CameraSolveOutcome::insufficient};
  CameraSolveSettings settings; // the settings it used
  TrackingLens lens;            // the solved (or supplied) calibration, known = true when usable
  bool lens_supplied{};         // the tracker's Known lens was used as given
  double scene_scale{1};
  std::array<double, 3> scene_origin{};
  std::int64_t reference_pts{}; // the gauge camera's frame (scene frame defaults derive from it)
  std::vector<SolvedCamera> cameras; // sorted by pts, unique
  // The solved range's frames without a camera (source PTS, sorted): none passed the registration gate there
  // (spec 11.5: a published camera is always supported). The Solved Camera holds the nearest solved frame there
  // (Hold), or passes the camera's own values with Valid off.
  std::vector<std::int64_t> unsolved;
  std::vector<SolvedTrack> tracks;   // in the tracker's record order at solve time
  CameraSolveDiagnostics diagnostics;
  std::string message;          // the outcome's explanation (shown in the Tracker tab status)
  // Derived lookup (index_camera_solve): record indices sorted by track id handle.
  std::vector<std::uint32_t> by_track;
  // Derived (index_camera_solve): each camera's camera -> world rotation as native Euler angles
  // (solved_euler), unwrapped along the cameras: the continuity hint of the Solved Camera's channels.
  std::vector<std::array<double, 3>> euler;
  // Derived (index_camera_solve): the mean solved camera centre (the side of the ground the cameras
  // stand on), so a scene frame is derived without a pass over the cameras (camera_scene.hpp).
  std::array<double, 3> center_mean{};
  friend bool operator==(const CameraSolve&, const CameraSolve&) = default;
};
// Native X-then-Y-then-Z Euler angles (degrees) of a camera -> world rotation (row-major 3 x 3). Of
// the two solutions and their whole turns, the one nearest `near` (continuity across frames, review
// m1); without one, the principal solution (Y within +-90 degrees). At Y = +-90 degrees (gimbal lock)
// Z keeps `near`'s value and X takes the rest.
[[nodiscard]] std::array<double, 3> solved_euler(const std::array<double, 9>& rotation, const std::array<double, 3>* near) noexcept;
// Builds `by_track` and `euler` (call once after filling `tracks` and `cameras`, before sharing the snapshot).
void index_camera_solve(CameraSolve&);
// Whether the outcome publishes cameras (camera and depth, or rotation-only).
// The registration gate (spec 11.5: a published camera is always supported): a solved frame's camera rests on at
// least this many inliers, and on at least kCameraSolveFrameSharePercent of its observations of reconstructed tracks.
inline constexpr std::uint32_t kCameraSolveFrameInliers = 12;
inline constexpr std::uint32_t kCameraSolveFrameSharePercent = 30;
// The longest stretch of unsolved frames inside a solved range of `frames` frames that still leaves a usable camera
// path; a longer one (or more than 20 % of the range unsolved) makes the outcome Insufficient.
[[nodiscard]] constexpr std::uint32_t camera_solve_max_gap(std::uint32_t frames) noexcept { return frames / 50 > 6 ? frames / 50 : 6; }
[[nodiscard]] constexpr bool camera_solve_published(CameraSolveOutcome outcome) noexcept {
  return outcome == CameraSolveOutcome::camera_and_depth || outcome == CameraSolveOutcome::rotation_only;
}
inline constexpr std::size_t kCameraSolveCameraLimit = 100000;
inline constexpr std::size_t kCameraSolveObservationLimit = 2000000;
[[nodiscard]] bool valid_camera_solve(const CameraSolve&) noexcept;
// The camera on the source frame starting at `pts` (exact match), or null.
[[nodiscard]] const SolvedCamera* solved_camera_at(const CameraSolve&, std::int64_t pts) noexcept;
// A solved camera near the gauge (placement's camera fallback when the shown frame has none): the gauge
// camera (`reference_pts`), or, when the gauge frame ended up unsolved (the publication gate left it out;
// rare), the solved camera nearest to it, the earlier one on a tie. Null without cameras. The scene frame
// itself rests on the gauge pose, which stays fixed either way (camera_solve_reference_depth).
[[nodiscard]] const SolvedCamera* camera_solve_scene_reference(const CameraSolve&) noexcept;
// The median landmark depth seen from the gauge camera, the solver world's identity pose at its origin (fixed by
// construction, also when the publication gate leaves its frame unsolved; WRAP-A fix #9): the default scene frame's
// depth (solved_camera.hpp set_default_scene_frame). 1 for directions or no landmark in front.
[[nodiscard]] double camera_solve_reference_depth(const CameraSolve&);
// The track's record, or null.
[[nodiscard]] const SolvedTrack* solved_track(const CameraSolve&, Uuid track) noexcept;
// Per-track sample digests by the shared, immutable samples' identity (each entry keeps its samples
// alive, so a memoized address is never reused); a digest call keeps only the current tracks' entries.
using CameraSolveSampleMemo = std::unordered_map<const TrackSamples*, std::pair<std::shared_ptr<const TrackSamples>, std::uint64_t>>;
// Digest of what a solve reads from the tracker: each point track's samples, Enabled (base value and
// keys) and weight, the known lens and the settings. A changed digest makes an accepted solve outdated.
// `memo` (optional) skips re-hashing unchanged tracks' samples (review m6); the digest is the same.
[[nodiscard]] std::uint64_t camera_solve_inputs_digest(const MotionTrackerIntent&, const TrackingExclusion* keyed,
                                                       CameraSolveSampleMemo* memo = nullptr);
// Raw source pixels of solver-world point `world` seen by `camera` through `lens` (none behind it).
[[nodiscard]] std::optional<Point> solved_project(const SolvedCamera&, const TrackingLens&, const std::array<double, 3>& world) noexcept;
// Rotation matrix (row-major) of a unit quaternion (w, x, y, z).
[[nodiscard]] std::array<double, 9> solved_rotation_matrix(const std::array<double, 4>& q) noexcept;
// The one-line status for an accepted solve: outcome, RMS, coverage, the lens with its uncertainty
// where the outcome determined it (Ambiguous and Insufficient state what could not be determined
// instead), notes.
[[nodiscard]] std::string camera_solve_summary(const CameraSolve&);
// spec 12.4: "Rolling shutter or in-camera stabilization suspected (frames a-b): ..." with the
// affected range labelled by `frame_label` (a camera's PTS -> its frame number); empty when nothing
// is suspected.
[[nodiscard]] std::string camera_solve_warning(const CameraSolve&, const std::function<std::string(std::int64_t)>& frame_label);
// The unsolved frames as status text ("5 unsolved: 701–705, 710"; runs labelled by `frame_label`), empty without any.
[[nodiscard]] std::string camera_solve_unsolved_text(const CameraSolve&, const std::function<std::string(std::int64_t)>& frame_label);
// A track's solve error is high above this (px): twice the solve's RMS, at least 1 px (the Tracks
// list's High solve error filter, the point cloud's error colours and Clean Up's default).
[[nodiscard]] double camera_solve_high_error(const CameraSolve&) noexcept;
// A track's solve error is a warning above this (px): 1.5 times the solve's RMS, at least 0.75 px
// (three quarters of the high threshold). Per-track errors cluster below the observation RMS (on the
// city walk the median track is 0.73 x RMS): the warning band holds the clearly worse tracks (there
// about the worst tenth), not half of them.
[[nodiscard]] double camera_solve_warning_error(const CameraSolve&) noexcept;
// The snapshot's heap and inline bytes (memory bounds, TRACK-004 T4c): one immutable snapshot is shared by
// the document, every history entry holding it and the derived inspector data; it is never copied per step.
[[nodiscard]] std::size_t camera_solve_bytes(const CameraSolve&) noexcept;
// The snapshot as one shared object whose bytes (camera_solve_bytes) are reserved in the shared RAM ledger (the
// playback cache's budget, with the tracking samples) while any document, history entry or derived cache holds it:
// accepted solves, decoded and copied ones. A new solve (`required` false) throws "Tracking memory budget exhausted;
// previous result retained" when the budget refuses it (the accepted solve then stays as it was). A decoded or
// copied snapshot is the document's own bounded data (`required`): it is always accounted and never refused, so
// memory pressure never prevents opening a document or a Duplicate / Paste.
[[nodiscard]] std::shared_ptr<CameraSolve> make_accounted_camera_solve(CameraSolve&&, bool required = false);
} // namespace vecto::core
