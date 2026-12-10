#pragma once
// Camera Track (TRACK-003 T3a-1; motion-tracking.md 4.9 steps 2-3, 11.3-11.5, 13): one background job
// on the tracking lane that decodes the playback range once, detects well-spread automatic features
// (spatial buckets, analysis masks, the known lens), tracks them forward with the point tracker's
// lanes, keeps tracks of a minimum lifetime as automatic tracks, then runs the camera solve
// (consensus check, Auto or Rotation-only). Solve alone re-solves the tracker's current tracks
// without decoding. Workers read an immutable request snapshot; the commands accept the result
// only while the tracker still matches it (stale results are rejected).
#include "vecto/core/camera_solver.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/tracking_masks.hpp"
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <unordered_set>
#include <vector>

namespace vecto::core {
class Document;
struct AnimationTrack;
class VideoFrameSource;
class TrackingAutoMaskProducer;
struct ImagePixels;
// Automatic tracks shorter than this many frames are not kept (too little support to solve).
inline constexpr std::size_t kCameraTrackMinLifetime = 8;
struct CameraTrackRequest final {
  bool track{true};                              // detect and track first (Camera Track); false: Solve only
  bool refine{};                                 // Solve from the accepted solution whatever the Mode (Refine button)
  std::shared_ptr<const Document> document;      // the snapshot the job reads
  Uuid tracker, footage;
  MotionTrackerIntent intent;                    // the tracker at launch (its records are shared pages)
  std::shared_ptr<VideoFrameSource> reader_source;
  double fps{24};
  int timeline_begin{}, timeline_end{};          // the playback range
  std::shared_ptr<const TrackingMaskSampler> masks;
  std::shared_ptr<TrackingAutoMaskProducer> auto_masks; // null: Auto Masks off
  TrackingAnalysisInputs inputs;                 // digests the automatic tracks' provenance records
  // Automatic tracks something links to (constraints, graph samples, keyed channels): kept as they
  // are and solved with the new run's tracks; every other automatic track is replaced.
  std::vector<Uuid> keep;
};
struct CameraTrackTiming final {
  double decode{}, track{}, detect{}, solve{};   // seconds: decoding, KLT tracking, feature detection, the solve
  double match{};                                // seconds the learned matcher spent beside decoding (camera_track_matching.hpp)
  std::size_t frames{}, features{};              // frames analysed, features tracked over all frames
  std::size_t peak_bytes{};                      // largest resident footprint of the job's own buffers
};
struct CameraTrackSnapshot final {
  bool finished{}, stopped{};
  std::string stage;                 // "Tracking features", "Solving: Estimating focal length", ...
  double fraction{};                 // 0..1 of the whole job
  std::size_t frames{}, total{}, live{}, tracks{};
  std::string error;
  std::shared_ptr<const ImagePixels> pixels;  // the newest analysed frame (Follow)
  std::optional<int> timeline_frame;
  // Results: the frame table and automatic tracks (Camera Track), and the solve (null when stopped
  // before it, or nothing could be solved). `reference_depth`: the median landmark depth in the
  // gauge camera (solver units), which the scene frame scales to the artboard.
  std::shared_ptr<const TrackingFrameTable> frames_table;
  std::shared_ptr<const std::vector<PointTrackIntent>> automatic; // shared: polling copies no track records
  std::shared_ptr<CameraSolve> solve;
  double reference_depth{};
  CameraTrackTiming timing;
  std::string algorithm;
};
class CameraTrackJob final {
 public:
  explicit CameraTrackJob(CameraTrackRequest);
  ~CameraTrackJob();
  CameraTrackJob(const CameraTrackJob&) = delete;
  CameraTrackJob& operator=(const CameraTrackJob&) = delete;
  void stop() noexcept;
  [[nodiscard]] CameraTrackSnapshot snapshot() const;
  [[nodiscard]] const CameraTrackRequest& request() const noexcept { return request_; }
 private:
  struct State;
  CameraTrackRequest request_;
  std::shared_ptr<State> state_;
};
// The solve problem of a tracker over the source frames [first_pts, last_pts] of its table: its point
// tracks' valid samples there on frames where their Enabled is on (manual tracks weigh more), the
// tracker's known lens, the image centre otherwise. `pts` receives each frame index's start PTS.
[[nodiscard]] CameraSolveProblem camera_solve_problem(const MotionTrackerIntent&, const TrackingExclusion* keyed, std::int64_t first_pts,
                                                      std::int64_t last_pts, std::vector<std::int64_t>& pts);
// The automatic tracks a Camera Track re-run, Delete Automatic Tracks and Clean Up's deletion keep
// (T3a-1 review M5, T3a-2 review M4), in two disjoint sets:
// - linked: something references them: Track constraint targets, graph samples (Link to Track, Track
//   Sample, Corner Pin / Envelope / Follow Surface links, stabilization) and keyed channels other than
//   Enabled (the attach offset);
// - corrected: the user changed them (tracking_track_corrected).
struct KeptAutomaticTracks final {
  std::unordered_set<Uuid> linked, corrected;
  [[nodiscard]] bool contains(const Uuid& id) const { return linked.contains(id) || corrected.contains(id); }
  [[nodiscard]] std::size_t size() const noexcept { return linked.size() + corrected.size(); }
};
[[nodiscard]] KeptAutomaticTracks kept_automatic_tracks(const Document&, const Uuid& tracker_id, const MotionTrackerIntent&);
// Whether the user corrected a track: it is locked; renamed from its generated name ("Auto N"); has a
// manual key beyond its seed or a moved key (input revision above 1); its Enabled is turned off; its
// attach point is moved; or its Enabled animation (`enabled`, may be null) is anything but exactly the
// keys Clean Up wrote (PointTrackIntent::cleanup_keys): hand-set, moved, deleted or re-valued keys, or a
// disabled Enabled track. Clean Up's own keys alone are no correction (they describe its validity).
[[nodiscard]] bool tracking_track_corrected(const PointTrackIntent&, const AnimationTrack* enabled);
// The fingerprint of an Enabled animation track's state and keys (never 0), recorded by Clean Up.
[[nodiscard]] std::uint64_t tracking_enabled_keys_fingerprint(const AnimationTrack&);
// Refine (spec 11.3, 11.5): the accepted solve in `problem`'s terms (cameras on its frames by PTS,
// landmarks of its tracks by id, the gauge camera's frame, the lens and what the solve released).
[[nodiscard]] CameraSolveWarmStart camera_solve_warm_start(const CameraSolve&, const CameraSolveProblem&, const std::vector<std::int64_t>& pts);
// The snapshot of a solver result: cameras addressed by PTS, the inputs digest, the reference depth.
[[nodiscard]] std::shared_ptr<CameraSolve> camera_solve_snapshot(CameraSolveResult, const std::vector<std::int64_t>& pts,
                                                                 std::uint64_t inputs, double* reference_depth);
} // namespace vecto::core
