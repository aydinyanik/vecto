#pragma once
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/tracking_progress.hpp"
#include <memory>
#include <mutex>
#include <string>
namespace vecto::core {
class VideoFrameSource;
class TrackingAutoMaskProducer;
// Surface key templates (TRACK-002): the analyzer's state of a surface key, built from the key's
// own decoded frame, kept so runs that continue from a tracked sample (Stop and continue, single
// steps) track against that key without decoding it again. Shared by one editor's runs; bounded
// (least recently used out), each state's memory reserved in the playback cache.
inline constexpr std::size_t kTrackingSurfaceKeyCache = 16;
class TrackingSurfaceKeys final {
 public:
  struct Key final {
    Uuid track;
    TrackingSourceIdentity source;
    SourceFrameId frame;
    SurfaceQuad corners{};
    SurfaceTrackSettings settings;
    TrackingAnalysisInputs inputs; // the key's template excludes masked pixels and lives in the lens's ideal domain
    friend bool operator==(const Key&, const Key&) = default;
  };
  [[nodiscard]] std::shared_ptr<const AnalysisSurfaceState> find(const Key&);
  void store(Key, std::shared_ptr<const AnalysisSurfaceState>);
  [[nodiscard]] std::size_t size() const;
 private:
  mutable std::mutex mutex_;
  std::vector<std::pair<Key, std::shared_ptr<const AnalysisSurfaceState>>> entries_; // most recently used last
};
// One lane of a run: a track tracked from one start frame in one direction. A track can
// have several lanes (Retrack: from each correcting anchor, forward and backward).
struct TrackingJobTrack final {
  PointTrackIntent point; // immutable input record (its samples are shared, not copied)
  bool resolve_region{}; // size the pattern/search region from the exact start frame
  int direction{}; // 0: the request's direction
  std::optional<double> start; // source seconds of the lane's start frame; none: the request's start
  std::optional<std::int64_t> last_pts; // bounded repair: the lane ends after re-producing this frame
  // Track again on a held loss with the playhead beyond it: relocalisation attempts start on
  // this source time (the frames before it are stored as a gap), not right after the loss.
  std::optional<double> attempt_from;
  // Key Smooth: this lane re-tracks the `blend` frames that lead into its start key (from the
  // key toward them) and blends each into the accepted sample there, w = 1 - d / blend at d
  // frames from the key. It replaces nothing else, never moves a key and ends at a loss,
  // an excluded frame or the previous key.
  int blend{};
};
struct TrackingJobRequest final {
  std::vector<TrackingJobTrack> tracks; // decode once per frame for all of them
  std::shared_ptr<const TrackingFrameTable> frames; // the tracker's table when the run started
  TrackingSourceIdentity source;
  std::shared_ptr<VideoFrameSource> reader_source;
  double begin{}, end{}, start{};
  int direction{1}; bool single_step{};
  bool bounded{}; // every lane is bounded (Retrack): the playback range does not end the run
  std::shared_ptr<const Document> document;
  Uuid footage;
  double timeline_fps{24};
  int timeline_begin{}, timeline_end{}, timeline_current{};
  Uuid tracker; // the Motion Tracker (its tracks' animated Enabled excludes frames)
  std::shared_ptr<TrackingSurfaceKeys> surface_keys; // null: key templates are built for this run only
  // Analysis inputs (spec 9, 11.2): the mask snapshot (null: no masks), the known lens, and the
  // digests every provenance span of this run records.
  std::shared_ptr<const TrackingMaskSampler> masks;
  TrackingLens lens;
  TrackingAnalysisInputs inputs;
  std::shared_ptr<TrackingAutoMaskProducer> auto_masks{}; // Auto Masks (null: off), merged into the masks
};
// One track's accepted result.
struct TrackingJobResult final {
  Uuid id;
  std::uint64_t input_revision{};
  std::shared_ptr<const TrackSamples> samples;
  std::optional<AnalysisRegion> region; // resolved automatic region (resolve_region)
  bool lost{}; AnalysisLoss loss{};
  std::optional<int> lost_frame; // timeline frame showing the loss
  std::size_t tracked{}; // new valid frames this run
  std::size_t reacquired{}; // losses relocalised by verified descriptor matching
  std::vector<TrackingProvenance> provenance; // the spans this run produced, with their settings
};
struct TrackingJobSnapshot final {
  bool finished{}, stopped{};
  bool lost{}; // a single-track run stopped at its first loss
  bool range_end{}; // reached the range/footage end or the next manual anchor
  AnalysisLoss loss{}; // why a single-track run lost
  std::size_t completed{}, tracked{}; // frames analysed; tracked: new valid frames (most of any track)
  std::size_t lost_tracks{}, reacquired{};
  std::size_t budget_tracks{}; // lost tracks the keyframe budget refused to relocalise
  std::optional<AnalysisRegion> region; // single track: resolved automatic region
  std::string error, algorithm;
  std::vector<std::shared_ptr<const TrackingLiveFrame>> recent; // newest last, at most kTrackingRecentSamples
  std::optional<int> timeline_frame;
  std::shared_ptr<const ImagePixels> pixels;
  std::shared_ptr<const TrackingFrameTable> frames; // the table the results address
  std::vector<TrackingJobResult> results;
  std::size_t mask_frames{}; double mask_seconds{}; // analysis masks rasterised by the run, and their cost
};
class TrackingJob final {
 public:
  explicit TrackingJob(TrackingJobRequest);
  ~TrackingJob();
  TrackingJob(const TrackingJob&) = delete;
  TrackingJob& operator=(const TrackingJob&) = delete;
  void stop() noexcept;
  [[nodiscard]] TrackingJobSnapshot snapshot() const;
 private:
  struct State;
  std::shared_ptr<State> state_;
};
// Merges a run's new observations into the track's accepted samples: re-produced frames are
// replaced, every other sample is kept as it was (still valid). Returns the packed, encoded result.
// A surface passes its run's corners (index for index); a point track passes none.
[[nodiscard]] std::shared_ptr<const TrackSamples> finish_tracking_lane(const PointTrackIntent&, const TrackingFrameTable* old_frames,
    const TrackingFrameTable& frames, std::vector<TrackObservation> run, std::vector<TrackCorners> corners = {});
// Key Smooth: blends a blend lane's re-tracked samples (run[0] is the key, run[d] d frames from
// it) into the accepted samples: old + (1 - d / frames) * (new - old) where both are valid and
// the old one is no key. Positions only; flags, quality and error stay the old sample's. Each
// blended frame records the key's stamp and N in its provenance; a frame already blended toward
// the same key with the same N is left as it is (tracking from that key again never blends twice).
// Null samples: nothing changed.
struct TrackingBlend final {
  std::shared_ptr<const TrackSamples> samples;
  std::vector<TrackingProvenance> provenance; // one span per blended frame
};
[[nodiscard]] TrackingBlend blend_tracking_lane(const PointTrackIntent&, const TrackingFrameTable& frames,
    const std::vector<TrackObservation>& run, const std::vector<TrackCorners>& run_corners, int frames_count,
    const TrackingLens& lens = {});
// Whether a Key Smooth lead-in from the key at `key` (blending the side opposite `direction`) has
// frames left to blend: false when every valid frame it would reach already carries this key's
// blend with this N (the lane and its decoding are then skipped).
[[nodiscard]] bool tracking_blend_pending(const MotionTrackerIntent&, const PointTrackIntent&, const TrackingAnchor& key,
    int direction, int frames_count);
} // namespace vecto::core
