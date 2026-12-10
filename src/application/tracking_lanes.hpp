#pragma once
// Per-lane tracking state of a running job: KLT steps, verified reacquisition after a loss,
// anchor/bound ends and provenance spans. Lanes never depend on each other, so a track's
// result is identical alone or in any batch.
#include "tracking_job.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include <array>
#include <span>
#include <stop_token>
#include <tuple>

namespace vecto::core {
// Reacquisition window after a loss: at most one second of source frames, and 60 frames.
inline constexpr double kReacquireSeconds = 1;
inline constexpr std::size_t kReacquireFrames = 60;
// Valid positions a lane remembers for its motion prediction during a gap.
inline constexpr std::size_t kTrackingMotionHistory = 8;
struct TrackingLane final {
  // excluded: the track's Enabled is off on the frames being passed (stored as excluded samples,
  // no analysis); on the first frame it is on again the lane relocalises like after a loss.
  enum class State : std::uint8_t { pending, active, recovering, excluded, done };
  const TrackingJobTrack* track{};
  std::uint32_t slot{}; // the track's index in the job's track list (live samples)
  int direction{1};
  double start{}; // source seconds of the start frame
  std::optional<std::int64_t> last_pts; // bounded repair: ends after re-producing this frame (may narrow, see Retrack)
  State state{State::pending};
  bool interrupted{}; // Stop ended the lane's pass while it still ran (a Key Smooth lead-in is then not blended)
  std::shared_ptr<const TrackingEnabledTimes> enabled; // the track's keyed Enabled (null: on for the whole run)
  std::uint64_t keys{}; // provenance: the key stamp of the chain this lane produces
  Point position;
  // The last valid positions (newest last; consecutive frames since the start or the last
  // relocalisation): the prediction during a gap uses the feature's own motion before the
  // loss, never the last step, which an incoming occluder may already have dragged.
  std::array<Point, kTrackingMotionHistory> history{};
  std::size_t history_size{};
  TrackingExtent pattern, search;
  std::shared_ptr<const AnalysisReference> reference;
  std::vector<TrackObservation> result;
  std::optional<AnalysisRegion> region;
  bool lost{}; AnalysisLoss loss{};
  std::optional<int> lost_frame;
  std::size_t tracked{}, reacquired{};
  // While recovering: the keyframe (last valid frame), the gap's first lost sample, the
  // prediction (base position at result index `predict_index`, velocity per frame) and the
  // window (opened at the loss, or at `attempt_from`; `elapsed` frames of `window` used).
  std::shared_ptr<const AnalysisKeyframe> keyframe;
  std::int64_t keyframe_pts{};
  std::size_t gap_begin{}, elapsed{}, window{};
  bool window_open{};
  Point predict_base, predict_velocity;
  std::size_t predict_index{};
  bool fresh_loss{}; // lost on the frame just analysed; the pass assigns lost_frame and clears it
  std::shared_ptr<const ImagePixels> loss_pixels; // single-lane runs: the frame of the first loss
  // Provenance spans: (first result index, reference frame PTS, reacquired).
  std::vector<std::tuple<std::size_t, std::int64_t, bool>> spans;
  // Surface lanes: the corners of the last frame and the analyzer's state (key template, current
  // homography, internal reference); `relocalise`: the next step follows excluded frames.
  // `surface_key`: a lane starting from a tracked sample tracks against this key (the nearest
  // behind it in the run's direction); null: it starts on a key (or the track has none).
  std::array<Point, 4> corners{};
  std::shared_ptr<const AnalysisSurfaceState> surface;
  const TrackingAnchor* surface_key{};
  bool relocalise{};
  std::vector<TrackCorners> result_corners; // surface lanes: the corners of each `result` sample (index for index)
  TrackingLens lens; // the run's lens: a surface's position is its projective centre under it
  [[nodiscard]] bool running() const noexcept { return state == State::active || state == State::recovering || state == State::excluded; }
};
// Appends a result sample; a surface lane also its corners (point lanes carry none).
inline void push_lane_result(TrackingLane& lane, const TrackObservation& sample, const TrackCorners& corners) {
  lane.result.push_back(sample);
  if (lane.track->point.is_surface()) lane.result_corners.push_back(corners);
}
// Starts the pending lanes whose start time lies in `image`'s frame (the decoded frame of the pass).
void activate_tracking_lanes(std::span<TrackingLane* const>, const TrackingJobRequest&, MotionAnalyzer&, const ImagePixels& image,
    std::stop_token = {});
// One frame step from `previous` to `next` for every running lane. Returns whether any lane sampled `next`.
bool step_tracking_lanes(std::span<TrackingLane* const>, MotionAnalyzer&, const ImagePixels& previous,
    const std::shared_ptr<const ImagePixels>& next, std::stop_token, bool keep_loss_pixels);
// Surface lanes (tracking_surface_lanes.cpp). Starting: the key state from the decoded start frame
// when the lane starts on a key; from a tracked sample, the state of its `surface_key` (the
// request's key cache, else that key's frame decoded once) resumed at the sample's corners
// (false: the region has too little of the frame or detail; the lane is then lost on its start).
bool start_surface_lane(TrackingLane&, MotionAnalyzer&, const ImagePixels& image, const TrackingJobRequest&, std::stop_token);
// The key a surface run from a sample at `frame` tracks against: the nearest key behind it in the
// run's direction, else the nearest on its other side; null: the track has no other key.
[[nodiscard]] const TrackingAnchor* tracking_surface_key(const PointTrackIntent&, const SourceFrameId& frame, int direction) noexcept;
// One frame step for the active surface lanes in one batch: a valid fit continues the lane; a
// loss ends it lost (its last valid corners held on the lost frame).
void step_surface_lanes(std::span<TrackingLane* const>, MotionAnalyzer&, const ImagePixels& previous,
    const std::shared_ptr<const ImagePixels>& next, std::stop_token, bool keep_loss_pixels);
// Ends a lane that is still recovering: it is lost and keeps only its gap's first lost sample
// (an excluded lane just ends: its excluded samples stay and it is not lost).
void give_up_tracking_lane(TrackingLane&);
// Retrack: a backward lane re-producing frames a forward lane of the same track already
// re-produced validly ends where that lane's valid result begins (no double tracking, and a
// lost result never replaces a valid one); a lane with nothing left to do is done.
void narrow_tracking_lanes(std::span<TrackingLane> lanes);
// The time-ordered provenance spans of a finished lane.
[[nodiscard]] std::vector<TrackingProvenance> tracking_lane_provenance(const TrackingLane&);
} // namespace vecto::core
