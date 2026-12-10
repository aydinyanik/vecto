#pragma once
// The error inspector of a camera solve (TRACK-004 T4c; motion-tracking.md 11.5 "Observability and
// repair"): derived, read-only data of one accepted snapshot, never authored and never keyed.
//   - SolveErrors (the snapshot alone): per solved frame its RMS (SolvedCamera::error, the observations
//     the solve used) and its worst inlier, with every observation of the frame listed worst first: the
//     error curves, the spike's worst tracks and the residual overlay all read it.
//   - SolveResiduals (the snapshot alone): each listed observation's observed position as the solve read it (raw
//     source px) for the residual lines from it to the reprojected landmark (so a line always equals its curve
//     point), and the residual heat: the plate binned into cells, each holding the mean inlier error over the
//     solved range (a lens or rolling-shutter misfit shows as a spatial pattern).
//   - SolveResidualMarks: the observations whose Enabled is off now (disabled since the solve), and those whose
//     tracked sample changed since (edited: moved, or no longer valid). Until the next solve the curves and the
//     overlay keep showing the accepted snapshot, with these marked.
// Each is built once per input identity and shared (immutable); the canvas and the inspector panel keep
// at most two of each (the bytes are reported by solve_errors_bytes / solve_residuals_bytes).
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/source_frame.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace vecto::core {
struct MotionTrackerIntent;
struct PointTrackIntent;
struct TrackingExclusion;
struct TrackingFrameTable;
// One observation of the snapshot: its track's record, its index in that record's observations, its
// reprojection error (source px) and whether the solve kept it as an inlier.
struct SolveErrorEntry final {
  std::uint32_t record{};
  std::uint32_t observation{};
  float error{};
  bool inlier{true};
};
// One solved frame (a camera of the snapshot, in its order).
struct SolveFrameErrors final {
  float rms{};                     // RMS over the observations the solve used (SolvedCamera::error)
  float worst{};                   // the largest inlier error on the frame (0: none)
  std::uint32_t inliers{}, outliers{};
  std::uint32_t first{}, count{};  // its entries in SolveErrors::entries, worst first
  std::uint32_t slot{};            // its position in the solved range (unsolved frames leave gaps)
};
struct SolveErrors final {
  std::shared_ptr<const CameraSolve> solve;
  std::vector<SolveFrameErrors> frames;   // per camera
  std::vector<SolveErrorEntry> entries;   // grouped by camera; within a camera by error, descending
  // Per record its first slot in `entry_of` (records + 1); per record observation its entry.
  std::vector<std::uint32_t> record_first, entry_of;
  std::uint32_t range_frames{};           // frames of the solved range: cameras and unsolved frames (Qt reserves "slots")
  float warning{}, high{};                // camera_solve_warning_error / camera_solve_high_error
  float peak_rms{}, peak_worst{};         // the largest frame RMS and worst over the solved range
  // Frames with fewer inliers than the registration gate (kCameraSolveFrameInliers). The solver never publishes
  // one (spec 11.5); a non-zero count would be a defect, and the curves mark such a frame as a problem.
  std::uint32_t weak{};
  [[nodiscard]] std::span<const SolveErrorEntry> on(std::size_t camera) const noexcept;
  [[nodiscard]] std::uint32_t entry(std::uint32_t record, std::uint32_t observation) const noexcept { return entry_of[record_first[record] + observation]; }
};
// Null without a snapshot.
[[nodiscard]] std::shared_ptr<const SolveErrors> make_solve_errors(std::shared_ptr<const CameraSolve>);
// What a click on a frame's spike selects: the tracks whose observation on that camera is an inlier above the high
// threshold (worst first, at most `limit`), else the inliers above the warning threshold, else the frame's worst
// inlier; never an observation the solve already rejected as an outlier (it does not shape the frame's RMS).
// Empty without an inlier.
[[nodiscard]] std::vector<Uuid> solve_frame_worst_tracks(const SolveErrors&, std::size_t camera, std::size_t limit = 64);
// One track's curve: each observation (camera index, error, inlier) in the record's frame order.
[[nodiscard]] const SolvedTrack* solve_errors_track(const SolveErrors&, Uuid track) noexcept;

// The residual heat's cells: about kSolveHeatCells along the plate's shorter side.
inline constexpr std::uint32_t kSolveHeatCells = 16;
struct SolveResiduals final {
  std::shared_ptr<const SolveErrors> errors;
  std::uint32_t width{}, height{};                  // the solved source frame size, px
  std::vector<std::array<float, 2>> tracked;        // per entry: the observed position the solve read (raw source px)
  std::vector<std::optional<SourceFrameId>> frames; // per camera: its source frame in the tracker's table
  // Heat: columns x rows cells of `cell` source px (row-major from the top left); per cell the mean
  // inlier error and the inliers counted (a cell without any has a NaN mean).
  std::uint32_t columns{}, rows{};
  float cell{};
  std::vector<float> heat;
  std::vector<std::uint32_t> heat_count;
  float heat_peak{};                                // the largest cell mean
};
// The observed positions and the heat come from the snapshot; the tracker gives the plate size and its frame
// table (each camera's source frame, for the marks). Null without errors.
[[nodiscard]] std::shared_ptr<const SolveResiduals> make_solve_residuals(std::shared_ptr<const SolveErrors>, const MotionTrackerIntent&);
// Marked observations: per camera the entry indices in `entries[offsets[c] .. offsets[c + 1])`, ascending.
struct SolveResidualMarks final {
  std::vector<std::uint32_t> offsets;  // cameras + 1
  std::vector<std::uint32_t> entries;
  [[nodiscard]] std::span<const std::uint32_t> on(std::size_t camera) const noexcept;
  [[nodiscard]] bool contains(std::size_t camera, std::uint32_t entry) const noexcept;
  friend bool operator==(const SolveResidualMarks&, const SolveResidualMarks&) = default;
};
// The entries whose observation is excluded now (the track's Enabled is off on that frame, or the track is gone).
[[nodiscard]] SolveResidualMarks solve_residuals_disabled(const SolveResiduals&, const MotionTrackerIntent&, const TrackingExclusion*);
// An observation is edited since the solve when the track's current sample there moved more than this from the
// observed position the solve read (raw source px), or is no longer a valid sample.
inline constexpr float kSolveEditedPx = .01f;
// Record `record`'s edited observations (indices into its observations) against `point`'s current samples on the
// tracker's frame table `frames`.
[[nodiscard]] std::vector<std::uint32_t> solve_record_edited(const SolveErrors&, std::uint32_t record, const TrackingFrameTable& frames,
                                                             const PointTrackIntent& point);
// Marks from per-record observation lists (`by_record[r]`: indices into record r's observations).
[[nodiscard]] SolveResidualMarks solve_residual_marks(const SolveErrors&, std::span<const std::vector<std::uint32_t>> by_record);
// Accounted bytes (memory bounds, spec 14 TRACK-004).
[[nodiscard]] std::size_t solve_errors_bytes(const SolveErrors&) noexcept;
[[nodiscard]] std::size_t solve_residuals_bytes(const SolveResiduals&) noexcept;
[[nodiscard]] std::size_t solve_residual_marks_bytes(const SolveResidualMarks&) noexcept;
} // namespace vecto::core
