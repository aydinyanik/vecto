#pragma once
// A track's animated Enabled (tracking.track.<id>.enabled, Boolean, Step) on source frames, and the
// one validity rule every consumer applies (spec 4.3, 6.5): a frame is usable only when its stored
// sample is valid AND the track's Enabled is on there. Stored samples are never rewritten for it
// (turning Enabled on again restores them). Tracking jobs, the Tracks list and status, Go to
// Problem, Retrack, the overlay and followers all decide it through tracking_excluded.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/motion_tracking_chunks.hpp"
#include "vecto/core/source_frame.hpp"
#include <memory>
#include <stop_token>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {
class Document;
struct AnimationTrack;
struct ImageIntent;
struct MotionTrackerIntent;
struct PointTrackIntent;
struct VideoCadence;
// A track's Enabled at the source times the footage's timeline frames show (sorted by time).
struct TrackingEnabledTimes final {
  std::vector<std::pair<double, bool>> times;
  friend bool operator==(const TrackingEnabledTimes&, const TrackingEnabledTimes&) = default;
};
// Whether the track is off on `frame`: off on a timeline frame that shows it; a source frame no
// timeline frame shows is off when the shown frame on either side of it is off.
[[nodiscard]] bool tracking_frame_excluded(const TrackingEnabledTimes&, const SourceFrameId&) noexcept;
// The rule: whether `point`'s Enabled is off on `frame`. `keyed` is the track's keyed Enabled
// (TrackingExclusion::times); null when its Enabled has no keys, so its base value holds on every
// frame (no per-frame cost).
[[nodiscard]] bool tracking_excluded(const PointTrackIntent&, const TrackingEnabledTimes* keyed, const SourceFrameId&) noexcept;
// The keyed Enabled of a tracker's tracks (tracks without Enabled keys are absent).
struct TrackingExclusion final {
  std::unordered_map<Uuid, std::shared_ptr<const TrackingEnabledTimes>> keyed;
  [[nodiscard]] const TrackingEnabledTimes* times(Uuid track) const noexcept;
  [[nodiscard]] bool same(const TrackingExclusion&) const noexcept; // equal times for the same tracks
};
// Every track of `tracker` with an enabled, keyed Enabled animation track, sampled at every timeline
// frame of the footage's span (the display rule: retime, trim and cadence). A tracker without
// Enabled keys costs one scan of its animation tracks.
[[nodiscard]] TrackingExclusion tracking_exclusion(const Document&, const ImageIntent& footage, Uuid tracker, double fps,
    const VideoCadence*, std::stop_token = {});
// The tracker's enabled, keyed Enabled animation tracks by track (one scan, no per-track lookup).
using TrackingEnabledAnimation = std::unordered_map<Uuid, const AnimationTrack*>;
[[nodiscard]] TrackingEnabledAnimation tracking_enabled_animation(const Document&, Uuid tracker);
// One track's Enabled at a timeline frame: its animation track, else its base value.
[[nodiscard]] bool tracking_enabled_at(const TrackingEnabledAnimation&, const PointTrackIntent&, double timeline_frame);
// Per-track counts under the rule, for lists and status (frames where Enabled is off count as
// excluded, never as valid, lost or older).
struct TrackingTrackFacts final {
  TrackSummary summary;
  std::size_t older{}; // valid samples older than a key or (with inputs) than a mask or lens edit
  std::size_t older_masks{}, older_lens{}; // of `older`: analysed under other mask (lens) inputs
  friend bool operator==(const TrackingTrackFacts&, const TrackingTrackFacts&) = default;
};
struct TrackingAnalysisInputs;
[[nodiscard]] TrackingTrackFacts tracking_track_facts(const MotionTrackerIntent&, const PointTrackIntent&, const TrackingEnabledTimes* keyed,
    const TrackingAnalysisInputs* inputs = nullptr);
} // namespace vecto::core
