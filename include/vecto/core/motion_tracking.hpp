#pragma once
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/dense_cloud_settings.hpp"
#include "vecto/core/motion_tracking_chunks.hpp"
#include "vecto/core/source_frame.hpp"
#include "vecto/core/tracking_extent.hpp"
#include "vecto/core/track_ref.hpp"
#include "vecto/core/tracking_surface.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/tracking_masks.hpp"
#include <array>
#include <cstdint>
#include <iterator>
#include <string_view>
#include <memory>
#include <optional>
#include <utility>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;
struct ImageIntent;
struct ImagePixels;
struct TrackingEnabledTimes;
struct TrackingSourceIdentity final {
  Uuid asset;
  std::string digest, interpretation;
  std::int32_t stream{}, time_base_num{1}, time_base_den{1};
  std::uint32_t width{}, height{};
  int orientation{1}, aspect_num{1}, aspect_den{1};
  std::array<int, 6> window{}; // data x/y, full x/y/width/height
  friend bool operator==(const TrackingSourceIdentity&, const TrackingSourceIdentity&);
};
inline constexpr std::size_t kTrackingResourceBudget = 256ULL << 20;
inline constexpr std::size_t kTrackingObservationLimit = 1000000;
inline constexpr std::size_t kTrackingPointLimit = 10000; // per tracker; the ledger bounds the document
// Largest Key Smooth (frames re-tracked before a key and blended into it).
inline constexpr int kTrackingKeySmoothMax = 30;
// Live frames a running job keeps for canvas display. A followed playhead can show a source
// frame tracked a few frames before the newest one (undisplayed source frames in between).
inline constexpr std::size_t kTrackingRecentSamples = 8;
// Mean forward-backward error (source px) the Tracks list's High error filter reports.
inline constexpr double kTrackingHighError = .5;
// Provenance of the accepted samples in [begin_pts, end_pts): the pattern/search boxes the
// run used, the frame whose pattern the samples were matched against from the span's start
// (the run's start frame, or the keyframe a reacquisition matched), the keys that existed
// when the chain was produced (`keys`: the track's key stamp then; a key with a later stamp
// on the samples' path makes them "older than key") and the run's Key Smooth.
// A reacquired span also records the frame it was relocalised on (`reacquired_pts`): the gap it
// jumped over lies between `reference_pts` and that frame, however later edits split the span.
// `blend_key`/`blend`: Key Smooth blended these samples toward the key with that stamp over that
// many frames (0: never blended); a run from the same key with the same N never blends them again.
// `masks`/`lens`: the analysis inputs the run used (TrackingAnalysisInputs; 0: none); samples
// produced under other inputs than the tracker's current ones are older than a mask (lens) edit.
struct TrackingProvenance final {
  std::int64_t begin_pts{}, end_pts{};
  TrackingExtent pattern, search;
  std::int64_t reference_pts{};
  bool reacquired{};
  std::uint64_t keys{};
  int key_smooth{};
  std::int64_t reacquired_pts{};
  std::uint64_t blend_key{};
  int blend{};
  std::uint64_t masks{}, lens{};
  friend bool operator==(const TrackingProvenance&, const TrackingProvenance&) = default;
};
// Replaces the provenance of `value`'s span (older entries keep only what lies outside it)
// and merges equal neighbours; entries stay sorted and disjoint.
void add_tracking_provenance(std::vector<TrackingProvenance>&, const TrackingProvenance& value);
// A manual key: the authored position of a track on one source frame. `stamp` orders when it
// was set (the track's input revision then); samples produced before it on its path are older.
struct TrackingAnchor final {
  SourceFrameId frame;
  Point position;
  std::uint64_t stamp{1};
  // A surface key: its four authored corners (TL, TR, BR, BL); `position` is their projective
  // centre. Zero for point tracks.
  std::array<Point, 4> corners{};
  friend bool operator==(const TrackingAnchor&, const TrackingAnchor&) = default;
};
struct PointTrackIntent final {
  Uuid id;
  std::string name{"Point 1"};
  bool enabled{true}; // animatable base value (tracking.track.<id>.enabled, Step): frames where it is off are excluded
  bool locked{}; // structural: nothing re-tracks, corrects or resizes a locked track
  int key_smooth{}; // job setting: frames before a key re-tracked from it and blended in (0 off)
  SourceFrameId seed_frame;
  Point seed;
  std::vector<TrackingAnchor> anchors; // ordered manual keys (the seed is the first); tracking stops at the next key
  TrackingExtent pattern{10, 10}, search{40, 40}; // job settings for the next run (accepted samples stay valid)
  Point attach; // attach point offset from the tracked pattern, source px (animatable base value)
  std::vector<TrackingProvenance> provenance; // sorted, disjoint spans of the accepted samples
  std::uint64_t input_revision{1}; // the latest key stamp; a run's chain records it as its provenance keys
  std::shared_ptr<const TrackSamples> samples; // accepted, frames through the tracker's table
  // Surface (planar) track settings; null for a point track. A surface track keeps every point
  // track rule (keys, Enabled, Lock, Key Smooth, provenance); its samples and keys carry corners
  // and its position is the corner quad's projective centre (what point consumers follow).
  std::shared_ptr<const SurfaceTrackSettings> surface{};
  // Created by Camera Track's feature detection (TRACK-003): structural. Replacing automatic tracks
  // never touches manual ones; a manual track weighs more in the camera solve.
  bool automatic{};
  // The fingerprint (tracking_enabled_keys_fingerprint) of the Enabled animation Clean Up left on
  // this track, 0 when Clean Up keyed none. Enabled keys that still match it are Clean Up's alone;
  // any other Enabled animation is a user correction (camera_track_protected_tracks).
  std::uint64_t cleanup_keys{};
  [[nodiscard]] bool is_surface() const noexcept { return surface != nullptr; }
  friend bool operator==(const PointTrackIntent& a, const PointTrackIntent& b);
};
// A tracker's track records in creation order, stored in copy-on-write pages: editing one
// track copies only its page, so history and job snapshots share every other page.
class TrackRecords final {
 public:
  static constexpr std::size_t kPageSize = 64;
  using Page = std::vector<PointTrackIntent>;
  class const_iterator final {
   public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = PointTrackIntent;
    using difference_type = std::ptrdiff_t;
    using pointer = const PointTrackIntent*;
    using reference = const PointTrackIntent&;
    const_iterator() = default;
    const_iterator(const TrackRecords* records, std::size_t page, std::size_t at) : records_(records), page_(page), at_(at) {}
    reference operator*() const noexcept { return (*records_->pages_[page_])[at_]; }
    pointer operator->() const noexcept { return &**this; }
    const_iterator& operator++() noexcept {
      if (++at_ == records_->pages_[page_]->size()) { ++page_; at_ = 0; }
      return *this;
    }
    const_iterator operator++(int) noexcept { auto copy = *this; ++*this; return copy; }
    friend bool operator==(const const_iterator& a, const const_iterator& b) noexcept { return a.page_ == b.page_ && a.at_ == b.at_; }
   private:
    const TrackRecords* records_{};
    std::size_t page_{}, at_{};
  };
  TrackRecords() = default;
  TrackRecords(std::initializer_list<PointTrackIntent> values) { for (const auto& value : values) push_back(value); }
  [[nodiscard]] std::size_t size() const noexcept { return size_; }
  [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
  [[nodiscard]] const PointTrackIntent& operator[](std::size_t index) const noexcept;
  [[nodiscard]] const PointTrackIntent& front() const noexcept { return pages_.front()->front(); }
  [[nodiscard]] const PointTrackIntent& back() const noexcept { return pages_.back()->back(); }
  [[nodiscard]] const_iterator begin() const noexcept { return {this, 0, 0}; }
  [[nodiscard]] const_iterator end() const noexcept { return {this, pages_.size(), 0}; }
  // Constant time (an id index shared by copies; per-track lookups never scan the records).
  [[nodiscard]] std::optional<std::size_t> index(Uuid id) const noexcept;
  [[nodiscard]] const PointTrackIntent* find(Uuid id) const noexcept;
  // Detaches only the page holding `index`; other copies keep their snapshot. A changed id is
  // found by a scan until check_ids (MotionTrackingFamily::set runs it) re-derives the index.
  [[nodiscard]] PointTrackIntent& write(std::size_t index);
  // write() of the animatable channels only (attach offset, Enabled): ids are untouched, so the
  // id index stays current (sampled documents write these on every frame).
  void write_channels(std::size_t index, Point attach, bool enabled);
  void check_ids();
  void push_back(PointTrackIntent);
  // Removes the listed tracks; only the pages that held them are rewritten.
  std::size_t erase(const std::vector<Uuid>& ids);
  // The id index's identity: copies share it; removing records (or changing ids) replaces it, so a
  // cache of something derived from which ids exist is current while it is the same.
  [[nodiscard]] std::weak_ptr<const void> id_index() const noexcept { return ids_; }
  [[nodiscard]] std::size_t page_count() const noexcept { return pages_.size(); }
  [[nodiscard]] const void* page_identity(std::size_t page) const noexcept { return pages_[page].get(); }
  // A handle on a page: unchanged while that page is (an edit detaches only the page it writes); a weak handle
  // keeps its identity unique for as long as a cache holds it.
  [[nodiscard]] std::weak_ptr<const void> page_handle(std::size_t page) const noexcept { return pages_[page]; }
  [[nodiscard]] std::size_t page_size(std::size_t page) const noexcept { return pages_[page]->size(); }
  friend bool operator==(const TrackRecords&, const TrackRecords&);
 private:
  void reindex();
  std::vector<std::shared_ptr<Page>> pages_;
  std::vector<std::size_t> starts_; // first record index of each page
  std::size_t size_{};
  // Id handle -> record index (the first record with that id). Copies share it; an edit that adds
  // or removes records rebuilds or extends its own copy.
  std::shared_ptr<std::unordered_map<std::uint32_t, std::size_t>> ids_;
  bool ids_checked_{true}; // false after write(): an id may have changed
};
struct MotionTrackerIntent final {
  Uuid owner; // footage is exclusively the immediate video parent
  TrackingSourceIdentity source;
  std::string algorithm; // provenance of the analysis that produced the accepted samples
  std::shared_ptr<const TrackingFrameTable> frames; // null until a run is accepted
  TrackRecords points;
  // Analysis inputs (spec 9, 11.2): the ordered analysis masks and the footage's known lens.
  // Structural; an edit makes results analysed under other inputs older (never re-solves).
  std::vector<TrackingMask> masks;
  // Auto Masks (tracking_masks.hpp): moving subjects and/or the sky found per analysed frame by the
  // optional models, excluded like an Exclude entry. Part of the mask inputs (digest), never animated.
  TrackingAutoMasks auto_masks{TrackingAutoMasks::off};
  TrackingLens lens;
  // Camera solve (TRACK-003, camera_solve.hpp): the job settings and the accepted, revisioned
  // snapshot (null: never solved). History and copies share the snapshot.
  CameraSolveSettings solve_settings;
  // Dense Point Cloud (TRACK-005, dense_cloud_settings.hpp): the settings of the next run. Analysis
  // inputs like the solve's Mode, never animated; no part of the solve's inputs, so an edit leaves
  // an accepted solve current.
  DenseCloudSettings dense;
  std::shared_ptr<const CameraSolve> solve;
  // The version of a saved solve that was dropped on load because another version of the application
  // wrote it (camera_solve_other_version; 0: none). Kept, and saved, until a new solve is accepted, so
  // the tracker can say "solve again"; never a solve itself.
  std::uint64_t stale_solve{};
  // Scene alignment (TRACK-003 T3b, camera_scene.hpp): the landmarks that set the solve's origin,
  // orientation and known-distance scale. Structural intent, re-applied to every accepted solve.
  CameraSceneAlignment scene;
  // The 3D Layer this tracker's new 3-D content goes into (the Solved Camera, Dense Point Clouds, new
  // Cards). Structural, never animated. Empty or no longer a 3D Layer of the tracker's artboard: the
  // artboard's 3D Layer is used (one is made when it has none) and recorded here.
  Uuid layer_3d;
  friend bool operator==(const MotionTrackerIntent&, const MotionTrackerIntent&);
};
// outdated: the footage content changed since tracking (relink); pending: the footage source
// is still opening (or unavailable), never reported as invalid.
enum class TrackingValidity { valid, outdated, invalid, pending };
[[nodiscard]] SourceImageDomain tracking_image_domain(const ImagePixels&);
[[nodiscard]] TrackingSourceIdentity tracking_source_identity(const ImageIntent&, const ImagePixels&);
[[nodiscard]] TrackingSourceIdentity tracking_source_identity(const ImageIntent&, const SourcePlate&);
// Whether the tracker's accepted samples still describe its footage parent.
[[nodiscard]] TrackingValidity tracking_validity(const MotionTrackerIntent&, const ImageIntent*);
// Full validation; with `previous`, pages shared with it are trusted (already validated).
[[nodiscard]] bool valid_motion_tracker(const MotionTrackerIntent&, const MotionTrackerIntent* previous = nullptr);
// `corners`: when given, a surface track's corners per observation (empty for a point track).
[[nodiscard]] std::vector<TrackObservation> tracking_observations(const MotionTrackerIntent&, const PointTrackIntent&,
    std::vector<TrackCorners>* corners = nullptr);
// The consumers' sample read (followers, the Track start): the valid sample showing
// `source_seconds` on a frame where the track's Enabled is on (tracking_excluded); none outside
// coverage, on a loss or on an excluded frame. `enabled`: the track's keyed Enabled
// (TrackingExclusion::times; null when it has no Enabled keys). The same parameter below.
// `corners`: when given and a sample is returned, a surface's corners there (unchanged for a point track).
[[nodiscard]] std::optional<TrackObservation> tracking_sample(const MotionTrackerIntent&, const PointTrackIntent&, double source_seconds,
    const TrackingEnabledTimes* enabled = nullptr, TrackCorners* corners = nullptr);
// Marker lookup: hide outside successful coverage; terminal loss holds the last
// valid position with lost state beyond its boundary until another tracked span.
[[nodiscard]] std::optional<TrackObservation> tracking_marker_sample(const MotionTrackerIntent&, const PointTrackIntent&, double source_seconds,
    TrackCorners* corners = nullptr);
// The provenance span holding the sample at `pts` (none: no run produced it).
[[nodiscard]] const TrackingProvenance* tracking_provenance_at(const PointTrackIntent&, std::int64_t pts) noexcept;
// Whether the key at `key_pts` lies in the gap a relocalised span jumped over (between its
// reference frame and the frame it was relocalised on): such a key is not on the path of that
// span's samples (`backward`: their direction).
[[nodiscard]] bool tracking_key_off_path(const TrackingProvenance&, std::int64_t key_pts, bool backward) noexcept;
// Whether a key was set after some run of the track, or (`inputs`: the tracker's current analysis
// inputs) some span was analysed under other inputs: only then can any sample be older.
[[nodiscard]] bool tracking_may_be_older(const PointTrackIntent&, const TrackingAnalysisInputs* inputs = nullptr) noexcept;
// A valid sample is older than a key when the key on its path (the nearest key at or before it
// for a forward sample, at or after it for a backward one) was set after its chain was
// produced. It stays valid until a run re-produces it (Track from the key, or Retrack). A frame
// where the track's Enabled is off is excluded, never older; a key on such a frame makes no
// sample older (it starts no run or Retrack interval, and runs from earlier keys stop at it).
// With `inputs`, a valid sample (not on a key's own frame) whose span was analysed under other mask
// or lens inputs is older too ("older than mask edit" / "older than lens edit"): the literal key
// model for analysis inputs; Retrack re-produces it.
enum class TrackingOlder : std::uint8_t { none, key, masks, lens };
[[nodiscard]] TrackingOlder tracking_older_reason(const PointTrackIntent&, const TrackObservation&, const TrackingEnabledTimes* enabled = nullptr,
    const TrackingAnalysisInputs* inputs = nullptr) noexcept;
[[nodiscard]] bool tracking_older(const PointTrackIntent&, const TrackObservation&, const TrackingEnabledTimes* enabled = nullptr,
    const TrackingAnalysisInputs* inputs = nullptr) noexcept;
[[nodiscard]] std::size_t tracking_older_count(const MotionTrackerIntent&, const PointTrackIntent&, const TrackingEnabledTimes* enabled = nullptr,
    const TrackingAnalysisInputs* inputs = nullptr);
// The track's first lost frame (including recovered occlusion gaps), else its first sample
// older than a key. Excluded frames (stored, or where Enabled is off) are no problem.
[[nodiscard]] std::optional<TrackObservation> tracking_first_problem(const MotionTrackerIntent&, const PointTrackIntent&,
    const TrackingEnabledTimes* enabled = nullptr, const TrackingAnalysisInputs* inputs = nullptr);
// First frame (in tracking direction) of the loss the marker shows at `seconds` (its own lost
// sample or a held loss).
[[nodiscard]] std::optional<TrackObservation> tracking_loss_start(const MotionTrackerIntent&, const PointTrackIntent&, double seconds);
// Where a stopped, lost track resumes when tracked again in `direction` from the frame at
// `seconds`: its last valid sample before the loss the marker shows (reacquisition runs first).
[[nodiscard]] std::optional<TrackObservation> tracking_resume_sample(const MotionTrackerIntent&, const PointTrackIntent&,
    double seconds, int direction);
// Bounded repair: from each manual key on a frame where Enabled is on, in each direction up to the
// next key: the adjacent lost or older-than-key samples, extended to the last sample of that
// direction there that is older than a key (or lost, produced on this key's path before it was
// set), so every older sample is reachable (a run stopped early leaves such a span after current
// samples). Excluded frames never end or start an interval.
struct TrackingRetrackInterval final {
  SourceFrameId start; // the anchor's frame
  int direction{1};
  std::int64_t last_pts{}; // inclusive last frame to re-produce
  friend bool operator==(const TrackingRetrackInterval&, const TrackingRetrackInterval&) = default;
};
[[nodiscard]] std::vector<TrackingRetrackInterval> tracking_retrack_intervals(const MotionTrackerIntent&, const PointTrackIntent&,
    const TrackingEnabledTimes* enabled = nullptr, const TrackingAnalysisInputs* inputs = nullptr);
// Animated track channels on the tracker object: tracking.track.<track>.attach.x / .y
// (Number, source px) and tracking.track.<track>.enabled (Boolean, Step).
inline constexpr std::string_view kTrackingTrackPrefix = "tracking.track.";
enum class TrackingChannel : std::uint8_t { attach_x, attach_y, enabled };
[[nodiscard]] std::string tracking_channel_address(Uuid track, TrackingChannel);
[[nodiscard]] std::optional<std::pair<Uuid, TrackingChannel>> tracking_channel_of_address(std::string_view);
[[nodiscard]] std::string tracking_attach_address(Uuid track, int axis);
[[nodiscard]] std::optional<std::pair<Uuid, int>> tracking_attach_of_address(std::string_view);
[[nodiscard]] inline std::string tracking_enabled_address(Uuid track) { return tracking_channel_address(track, TrackingChannel::enabled); }
// "Point N" with the lowest N no current track name uses.
[[nodiscard]] std::string next_tracking_point_name(const TrackRecords&);
// "Surface N", by the same rule.
[[nodiscard]] std::string next_tracking_surface_name(const TrackRecords&);
// Copies: Track constraint targets (and graph Track Samples) in `copy` whose tracker was copied
// (`cloned`: source node text -> copy) follow the copy's renewed tracks, matched by record order;
// targets of uncopied trackers keep their track.
void remap_copied_track_targets(Document& copy, const Document& source, const std::unordered_map<std::string, Uuid>& cloned);
// Decoded, oriented source pixels <-> the footage's centered local rectangle (`source`: source
// pixel size, `object`: the footage object's size). Markers and Track followers share it.
[[nodiscard]] inline Point tracking_source_to_local(Point p, Point source, Point object) noexcept {
  return {(p.x / source.x - .5) * object.x, (p.y / source.y - .5) * object.y};
}
[[nodiscard]] inline Point tracking_local_to_source(Point p, Point source, Point object) noexcept {
  return {(p.x / object.x + .5) * source.x, (p.y / object.y + .5) * source.y};
}
} // namespace vecto::core
