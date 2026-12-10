#pragma once
// Track constraint (docs/features/motion-tracking.md 6.2 Point Follow, 6.4, 6.5): objects that
// follow point tracks of a Motion Tracker. A target names the tracker (its `object`) and one
// track with the attach point captured with the offsets (ConstraintTarget::track).
//
// Sampling reads accepted samples only (no decode, no displayed plate): the source time is the
// footage's own frame correspondence (trim, speed, reverse, Time Remap, duplicate removal),
// frame A's sample is used, and across an interpolated retime frame the attach point moves by
// the draw's fraction toward frame B. Lost samples and frames where the track's Enabled is off
// are ordinary losses (tracking_excluded); samples older than a key stay valid. Hold and the
// frozen Rotation/Scale fit read samples of the same tracked interval only, never a previous
// evaluation, so seek, scrub, playback, export and background lanes agree.
//
// Cost: per pass, each referenced tracker resolves its footage, source time and frame once;
// a target then costs O(log runs) of its own track (TrackRecords::index is constant time), so
// it does not grow with the number of tracks a tracker holds. Hold scans its own track's
// samples outward from the frame, up to the nearest valid sample (never past the nearer side).
// The frozen fit reads the interval's fit-capable frames from a bounded memo shared across
// passes and lanes (built once per tracking/Enabled change by one pass over the targets' samples),
// so a frozen frame costs O(log runs) plus a few fit attempts, whatever the interval's length.
//
// Motion probes inside a frame's shutter (`shutter_center`, temporal_track_sample.hpp) keep the
// centre frame's identity and move each valid, unheld sample along the cubic path of its interval
// by the clip mapping's offset from the centre, so Motion Blur sees the tracked motion; the centre
// itself is unchanged.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/motion_tracking_chunks.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/temporal_track_sample.hpp"
#include "vecto/core/tracking_plate_warp.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;
struct ConstraintTagState;
struct ImageIntent;
struct MotionTrackerIntent;
struct PointTrackIntent;
struct TrackingEnabledTimes;
struct TrackingExclusion;

// A target's attach point (tracked sample plus the track's sampled attach offset) now.
struct TrackTargetSample final {
  bool valid{};  // a usable sample: valid now (interpolated across a retimed frame), or held
  bool held{};   // Hold: the nearest valid sample of the same tracked interval
  Point source{};  // source pixels
  double quality{};  // the tracker's match score of the sample now (a key: 1; held or lost: 0), diagnostic only
  std::string problem;  // structural: no tracker or track, no footage, mismatched footage
  std::string note;     // ordinary: lost, excluded, held, disabled tracker, changed footage
};

// The similarity of the tracks' captured references onto their current attach points, in the
// footage's local space (aspect-correct): rotation in degrees (Y down), uniform scale factor.
struct TrackFit final {
  double rotation{};
  double scale{1};
  bool frozen{};  // taken from another frame of the interval (fewer than two valid targets now)
};

// The source frame a tracker's footage shows on the lookup's frame (Stabilize reads its own
// series there). Borrowed from the lookup's document; valid while the lookup lives.
struct TrackFrame final {
  const MotionTrackerIntent* intent{};
  const ImageIntent* image{};
  std::string problem;  // structural: no tracker, no footage, mismatched footage
  std::string note;     // ordinary: no sample can be read on this frame (or read with this note)
  bool usable{};
  std::optional<std::int64_t> origin;  // the footage's frame origin, when its source knows it
  const TrackingSegment* segment{};    // frame A's tracked interval
  std::optional<TrackingFrameRef> a, b;
  double fraction{};  // toward frame B across an interpolated retime frame
  TemporalOffset shutter;  // a motion probe's offset from its shutter centre (zero otherwise)
  double seconds{};        // the clip-relative source time frame A shows
  Point source_size{}, object_size{};
};

// Closed-form weighted 2-D similarity (rotation and uniform scale about the weighted reference
// centroid) of reference points onto current points; none for fewer than two pairs, coincident
// references (under 1/1000 px apart) or a collapsed current set.
struct TrackFitPair final {
  Point reference, current;
  double weight{};
};
[[nodiscard]] std::optional<TrackFit> track_similarity(const std::vector<TrackFitPair>&);

// One evaluated frame of one document. Not thread safe; one per constraint pass.
class TrackConstraintLookup final {
 public:
  // `frame`: the timeline frame `sampled` was sampled at (its trackers carry the attach offsets
  // and Enabled values sampled there). `authored`, when given, keys the keyed-Enabled memo
  // shared across frames and lanes. `final_quality` (export) waits for the footage's timing
  // analysis like the footage draw (EvaluationQuality::final or a playback-cache worker).
  // `shutter_center`: the frame whose shutter this motion probe samples (EvalContext); samples keep
  // that frame's identity and follow their interval's path to `frame`.
  // `stop`: a background run's cancellation, which ends the wait for the footage timing.
  TrackConstraintLookup(const Document& sampled, double frame, const Document* authored = nullptr,
                        bool final_quality = false, std::optional<double> shutter_center = std::nullopt,
                        std::stop_token stop = {});
  ~TrackConstraintLookup();
  TrackConstraintLookup(const TrackConstraintLookup&) = delete;
  TrackConstraintLookup& operator=(const TrackConstraintLookup&) = delete;

  // `corners`: when given and the track is a surface, its four corners (source px, no attach
  // offset) of the same sample the result reports: now, interpolated toward frame B, moved with a
  // shutter tap, a key on its own frame, or held. Untouched for a point track or no usable sample.
  // `solved` (Use Solved Point, TRACK-003 T3b): the track's landmark reprojected through the
  // tracker's solved camera on this frame (moved along the camera's path inside a shutter), valid
  // where the track is lost or excluded; where the solve has no camera or landmark the tracked
  // sample is used with a note. Hold keeps the nearest solved camera then.
  [[nodiscard]] TrackTargetSample sample(const ConstraintTarget&, bool hold, TrackCorners* corners = nullptr, bool solved = false);
  // The footage the target's tracker follows (empty: none) and its source -> local mapping (the raw
  // plate; Stabilize and Surface Stabilize read the samples there).
  [[nodiscard]] Uuid footage(const Uuid& tracker);
  [[nodiscard]] std::optional<Point> to_local(const Uuid& tracker, Point source);
  // The tracker's footage's plate warp on this frame (tracking_plate_warp.hpp), read from `evaluated`
  // (default: the lookup's document, which carries the frame's graph writes in the constraint pass
  // and the UI; a graph pass passes its placement document). Memoized per document.
  [[nodiscard]] const TrackingPlateWarp& plate_warp(const Uuid& tracker, const Document* evaluated = nullptr);
  // Source pixels -> the displayed footage-local position: to_local, then the plate warp. None on a
  // domain miss; with `problem` set when the warp is unsupported.
  [[nodiscard]] std::optional<Point> to_displayed(const Uuid& tracker, Point source, std::string* problem = nullptr,
                                                  const Document* evaluated = nullptr);
  // The fit of the tag's weighted targets on its first target's tracker now; with fewer than two
  // valid targets (or coincident references) the fit of the nearest frame of the same tracked
  // interval where two are valid (the earlier on a tie); none when no such frame exists.
  [[nodiscard]] std::optional<TrackFit> fit(const ConstraintTag&);
  // The tracker's source frame now, and a track's keyed Enabled (null: its base value holds) with
  // the shared exclusion it lives in (identity for memos; empty without Enabled keys).
  [[nodiscard]] TrackFrame frame_of(const Uuid& tracker);
  [[nodiscard]] const TrackingEnabledTimes* enabled_times(const Uuid& tracker, const PointTrackIntent&);
  [[nodiscard]] std::shared_ptr<const TrackingExclusion> exclusion(const Uuid& tracker);
  [[nodiscard]] const Document& document() const noexcept { return doc_; }

 private:
  struct Tracker;
  Tracker& tracker(const Uuid&);
  const TrackingEnabledTimes* keyed(Tracker&, const PointTrackIntent&);
  const Document& doc_;
  const Document* authored_;
  double frame_;
  bool final_quality_;
  std::optional<double> shutter_center_;
  std::stop_token stop_;
  std::unordered_map<Uuid, std::unique_ptr<Tracker>> trackers_;
  std::unordered_map<Uuid, std::optional<TrackFit>> fits_;
};

// A track's valid, included sample at one table frame: its stored sample, else (no run covers the
// frame) a key on that frame. Track and Stabilize read samples only through this rule.
[[nodiscard]] std::optional<Point> track_point_at(const TrackingFrameTable&, const PointTrackIntent&, TrackingFrameRef,
                                                  const TrackingEnabledTimes* keyed);

// Diagnostics: frames the frozen Rotation/Scale fit has examined in this process (samples read
// while its memo is built, plus fit attempts). Tests bound the repeated-frame cost with it.
[[nodiscard]] std::uint64_t track_fit_probe_count() noexcept;

// A Track tag's candidates in its channel space (World: artboard; Local: the owner's parent,
// `parent` its world matrix), over the targets the pass resolved. Each target's state gets its
// attach point (`pivot`, `frame_position`, artboard space) and its attach frame's world axes
// (`frame_stretch`, `frame_rotation`), which Set Offset and offset drags measure in. Position
// offsets lie along the frame's axes; the frame turns with the fit and the footage only when the
// tag writes rotation, and scales only when it writes scale. Rotation and Scale pass the incoming
// pose through without a fit. `world` reads the pass's evaluated world matrices.
struct TrackCandidate final {
  ConstraintPose pose;
  double weight{};
};
using TrackWorld = std::function<std::optional<AffineTransform>(const Uuid&)>;
[[nodiscard]] std::vector<TrackCandidate> track_constraint_candidates(
    TrackConstraintLookup&, const ConstraintTag&, const std::vector<const ConstraintTarget*>& resolved,
    const ConstraintPose& from, bool local, const AffineTransform& parent, const TrackWorld& world,
    ConstraintTagState& state, std::string& problem);
}  // namespace vecto::core
