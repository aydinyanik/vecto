#pragma once
// Clean Up of a camera solve's tracks (TRACK-003 T3a-2; motion-tracking.md 11.5 repair): the
// observations and tracks the accepted solve found bad, chosen by thresholds, become Enabled-off
// frames (nondestructive: keys on the track's Enabled; turning it on restores the samples), and
// optionally the affected automatic tracks are deleted instead. By default only uncorrected automatic
// tracks are touched: manual tracks and automatic tracks the user corrected stay on unless asked for.
// Manual tracks are never deleted, linked or corrected automatic tracks are disabled instead of
// deleted, locked tracks are skipped. The thresholds are inputs of one command (not authored, not
// animated).
#include "vecto/core/camera_solve.hpp"
#include <cstdint>
#include <memory>
#include <unordered_set>
#include <vector>

namespace vecto::core {
struct MotionTrackerIntent;
inline constexpr double kCleanupPixelsMax = 100, kCleanupPercentMax = 50;
inline constexpr int kCleanupFramesMax = 1000;
struct CameraCleanupSettings final {
  bool bad_frames{true}; double bad_frame_px{2};    // observations whose reprojection error exceeds this
  bool worst{}; double worst_percent{2};            // the worst share of all observations
  bool short_lived{true}; int short_frames{10};     // tracks with fewer valid frames in the solved range
  bool high_error{true}; double high_error_px{2};   // tracks whose solve error (RMS) exceeds this
  bool delete_automatic{};                          // delete affected automatic tracks instead of disabling them
  bool corrected{};                                 // include manual and corrected tracks
  friend bool operator==(const CameraCleanupSettings&, const CameraCleanupSettings&) = default;
};
[[nodiscard]] bool valid_camera_cleanup_settings(const CameraCleanupSettings&) noexcept;
// Defaults from the accepted solve: bad frames above three times its RMS (at least 1.5 px), high
// error at camera_solve_high_error, short-lived below 10 valid frames (Camera Track keeps automatic
// tracks of at least 8 frames: only the barely admitted ones), manual and corrected tracks excluded.
[[nodiscard]] CameraCleanupSettings camera_cleanup_defaults(const CameraSolve&);
struct CameraCleanupPlan final {
  struct Track final {
    Uuid id;
    std::vector<std::int64_t> pts; // source frames (PTS, sorted) whose Enabled turns off
    bool whole{};                   // the whole track in the solved range (short-lived or high error)
  };
  std::vector<Track> disable;
  std::vector<Uuid> erase;          // automatic tracks to delete
  std::size_t frames{};             // frames disabled over all tracks
  std::size_t kept_linked{};        // linked or corrected automatic tracks disabled instead of deleted
  std::size_t kept_corrected{};     // manual or corrected tracks the thresholds match, left on (settings.corrected off)
  std::size_t locked{};             // affected locked tracks (skipped)
  [[nodiscard]] bool empty() const noexcept { return disable.empty() && erase.empty(); }
};
// What the plan reads, decoded once (the dialog keeps it while it is open, so scrubbing a threshold
// re-plans without decoding any track): each point track's valid frames in the solved range, its solve
// record and what protects it, and every observation's error in ascending order.
struct CameraCleanupInputs final {
  struct Track final {
    Uuid id;
    bool automatic{}, locked{};
    bool linked{};                  // something references this automatic track
    bool corrected{};               // a manual track, or an automatic track the user corrected
    std::vector<std::int64_t> frames; // valid frames in the solved range (PTS, ascending)
    const SolvedTrack* solved{};    // its record in `solve` (null: not part of it)
  };
  std::shared_ptr<const CameraSolve> solve;
  std::vector<Track> tracks;
  std::vector<float> errors;        // every observation's reprojection error, ascending
};
// The inputs for the tracker's accepted solve (no tracks without one). `linked`: automatic tracks that
// constraints, graph samples or keyed channels reference; `corrected`: automatic tracks the user
// corrected (camera_track_job.hpp's kept_automatic_tracks).
[[nodiscard]] CameraCleanupInputs camera_cleanup_inputs(const MotionTrackerIntent&, const std::unordered_set<Uuid>& linked,
                                                        const std::unordered_set<Uuid>& corrected);
[[nodiscard]] CameraCleanupPlan camera_cleanup_plan(const CameraCleanupInputs&, const CameraCleanupSettings&);
} // namespace vecto::core
