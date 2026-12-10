#pragma once
// Compact accepted tracking storage: one source-frame table per tracker and one
// immutable sample chunk per track that addresses frames through it.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/source_frame.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
// A surface sample's four corners (TL, TR, BR, BL, source px). Surface tracks carry them beside
// their observations (parallel vectors), so a point observation never grows by them.
using TrackCorners = std::array<Point, 4>;
// Expanded observation (one source frame of one track). Analysis and merging use it
// transiently; accepted documents store TrackSamples. A surface's corners travel beside it
// (TrackCorners, index for index); `position` is their projective centre.
struct TrackObservation final {
  SourceFrameId frame;
  Point position;
  float quality{}, error{};
  bool valid{true};
  bool backward{}; // tracked from a later frame (its chain follows the next key, not the previous one)
  bool excluded{}; // not valid: the track's animated Enabled was off on this frame (never a loss)
  friend bool operator==(const TrackObservation&, const TrackObservation&) = default;
};
// A source frame's presentation interval in the tracker's stream time base.
struct TrackingFrameSpan final {
  std::int64_t pts{}, end_pts{};
  friend bool operator==(const TrackingFrameSpan&, const TrackingFrameSpan&) = default;
};
// Immutable run of consecutive decoded source frames. A sample addresses a frame by
// (segment id, offset). Extending a segment backward lowers `first`, so offsets recorded
// earlier stay valid: accepting new frames never rewrites an unchanged track.
struct TrackingSegment final {
  std::uint32_t id{};
  std::int32_t first{}; // offset of frames.front()
  std::vector<TrackingFrameSpan> frames; // strictly increasing, disjoint
  [[nodiscard]] std::int32_t end() const noexcept { return first + static_cast<std::int32_t>(frames.size()); }
  friend bool operator==(const TrackingSegment&, const TrackingSegment&) = default;
};
struct TrackingFrameRef final {
  std::uint32_t segment{};
  std::int32_t offset{};
  friend bool operator==(const TrackingFrameRef&, const TrackingFrameRef&) = default;
};
// Every source frame any track of a tracker samples, stored once (SourceFrameId shares
// the tracker's stream, time base and origin).
struct TrackingFrameTable final {
  std::int32_t stream{}, time_base_num{1}, time_base_den{1};
  std::int64_t origin_pts{};
  std::vector<std::shared_ptr<const TrackingSegment>> segments; // time ordered, disjoint
  std::uint32_t next_segment{1};
  std::string encoded; // immutable compressed table (binary), produced once on the analysis lane
  std::shared_ptr<void> accounting; // runtime reservation, not serialized
  [[nodiscard]] const TrackingSegment* segment(std::uint32_t id) const noexcept;
  // The frame whose presentation interval contains `seconds` (clip-relative source time).
  [[nodiscard]] std::optional<TrackingFrameRef> at_time(double seconds) const noexcept;
  [[nodiscard]] std::optional<TrackingFrameRef> locate(const SourceFrameId&) const noexcept;
  [[nodiscard]] SourceFrameId frame(const TrackingSegment&, std::int32_t offset) const noexcept;
  [[nodiscard]] std::optional<SourceFrameId> frame(TrackingFrameRef) const noexcept;
  [[nodiscard]] bool compatible(const SourceFrameId&) const noexcept; // same stream, time base and origin
  [[nodiscard]] std::size_t size() const noexcept;
};
// Deep equality of the frame identities (memoized/accounting members excluded).
[[nodiscard]] bool operator==(const TrackingFrameTable&, const TrackingFrameTable&);
[[nodiscard]] bool same_tracking_frames(const std::shared_ptr<const TrackingFrameTable>&,
    const std::shared_ptr<const TrackingFrameTable>&) noexcept;

// 24 bytes per tracked frame. Quality and error are never negative, so their sign bits
// carry the lost and backward flags losslessly (a lost sample's quality 0 is -0). Quality
// never exceeds 1, so an excluded sample (not valid, Enabled off) stores the magnitude
// kTrackingExcludedQuality instead; its quality reads as 0.
inline constexpr float kTrackingExcludedQuality = 2;
struct TrackSample final {
  double x{}, y{};
  float signed_quality{}, signed_error{};
  [[nodiscard]] static TrackSample make(Point position, float quality, float error, bool valid, bool backward,
      bool excluded = false) noexcept {
    return {position.x, position.y, excluded ? -kTrackingExcludedQuality : std::copysign(quality, valid ? 1.f : -1.f),
        std::copysign(error, backward ? -1.f : 1.f)};
  }
  [[nodiscard]] bool valid() const noexcept { return !std::signbit(signed_quality); }
  [[nodiscard]] bool excluded() const noexcept { return signed_quality == -kTrackingExcludedQuality; }
  [[nodiscard]] bool backward() const noexcept { return std::signbit(signed_error); }
  [[nodiscard]] float quality() const noexcept { return excluded() ? 0.f : std::fabs(signed_quality); }
  [[nodiscard]] float error() const noexcept { return std::fabs(signed_error); }
  [[nodiscard]] Point position() const noexcept { return {x, y}; }
  friend bool operator==(const TrackSample& a, const TrackSample& b) noexcept {
    return a.x == b.x && a.y == b.y && std::bit_cast<std::uint32_t>(a.signed_quality) == std::bit_cast<std::uint32_t>(b.signed_quality) &&
        std::bit_cast<std::uint32_t>(a.signed_error) == std::bit_cast<std::uint32_t>(b.signed_error);
  }
};
// A surface sample's four corners as offsets from its position (x, y per corner, TL..BL):
// 32 bytes beside the 24-byte sample; the corners fully determine the frame's homography.
using TrackCornerOffsets = std::array<float, 8>;
// Samples of consecutive frames of one segment, starting at offset `first`.
struct TrackRun final {
  std::uint32_t segment{};
  std::int32_t first{};
  std::int64_t begin_pts{}, end_pts{}; // first frame start, last frame end (time order)
  std::vector<TrackSample> samples;
  std::vector<TrackCornerOffsets> corners{}; // surface tracks: one per sample; empty for point tracks
  friend bool operator==(const TrackRun&, const TrackRun&) = default;
};
[[nodiscard]] TrackCornerOffsets tracking_corner_offsets(Point position, const std::array<Point, 4>& corners) noexcept;
[[nodiscard]] std::array<Point, 4> tracking_corners(Point position, const TrackCornerOffsets&) noexcept;
// Compact per-track facts for lists, filters and status (never per-frame data).
struct TrackSummary final {
  std::uint32_t samples{}, valid{};
  std::uint32_t gaps{}; // lost samples between valid samples of one run (a recovered occlusion)
  std::uint32_t excluded{}; // samples on frames where the track's animated Enabled was off
  std::int64_t first_valid{}, last_valid{}; // first/last valid frame start PTS when valid > 0
  float mean_error{}; // mean forward-backward error of valid samples, source px
  // A loss tracking did not recover from (recovered gaps and excluded frames are not losses).
  [[nodiscard]] bool lost() const noexcept { return valid + gaps + excluded < samples; }
  friend bool operator==(const TrackSummary&, const TrackSummary&) = default;
};
struct TrackSamples final {
  std::vector<TrackRun> runs; // time ordered, disjoint
  TrackSummary summary;
  std::string encoded; // immutable compressed payload (binary), produced once on the analysis lane
  std::string diagnostic; // nonempty: the packed payload is retained but its samples were not admitted
  std::shared_ptr<void> accounting; // runtime reservation, not serialized
};
// Adds the consecutive source frames one run decoded (any order) to a table. New frames
// that continue a segment at its edge extend it (its offsets stay valid); others start a
// new segment. Unchanged: the base table itself; changed: a new, accounted and encoded
// table sharing every unchanged segment. Throws when decoded frames contradict the table.
[[nodiscard]] std::shared_ptr<const TrackingFrameTable> merge_tracking_frames(
    const std::shared_ptr<const TrackingFrameTable>& base, const SourceFrameId& identity,
    std::vector<SourceFrameId> consecutive);
// `corners`: when given, a surface track's corners per observation (cleared; empty for a point track).
[[nodiscard]] std::vector<TrackObservation> tracking_observations(const TrackingFrameTable&, const TrackSamples&,
    std::vector<TrackCorners>* corners = nullptr);
// Packs time-ordered observations whose frames all exist in the table; throws otherwise.
// `corners`: a surface track's corners, one per observation (stored too); empty for a point track.
[[nodiscard]] TrackSamples pack_tracking_samples(const TrackingFrameTable&, std::span<const TrackObservation>,
    std::span<const TrackCorners> corners = {});
[[nodiscard]] TrackSummary tracking_summary(const TrackingFrameTable&, const std::vector<TrackRun>&);
[[nodiscard]] const TrackSample* tracking_sample_at(const TrackSamples&, TrackingFrameRef) noexcept;
// The same sample found by a binary search over the time-ordered runs (`pts`: the frame's
// start): O(log runs), for per-frame consumers that must not scale with a track's runs.
[[nodiscard]] const TrackSample* tracking_sample_at(const TrackSamples&, TrackingFrameRef, std::int64_t pts) noexcept;
// The index of the run holding `ref` (none: the track has no sample there), by the same search.
[[nodiscard]] std::optional<std::size_t> tracking_run_at(const TrackSamples&, TrackingFrameRef, std::int64_t pts) noexcept;
// A surface sample's corners at `ref` (pts: its frame's start); none for a point track or no sample.
[[nodiscard]] std::optional<std::array<Point, 4>> tracking_corners_at(const TrackSamples&, TrackingFrameRef, std::int64_t pts) noexcept;
// Marker lookup at a displayed frame: the frame's own sample; otherwise a terminal loss
// is held at the last valid position until another tracked span. `ref` is the
// displayed frame in the table (none: not a table frame); pts is its start.
struct TrackMarkerSample final {
  const TrackSample* sample{};
  TrackingFrameRef frame; // the sample's own frame
  bool held{}; // a loss shown beyond its own frame
};
[[nodiscard]] std::optional<TrackMarkerSample> tracking_marker_at(const TrackSamples&,
    const std::optional<TrackingFrameRef>& ref, std::int64_t pts) noexcept;
[[nodiscard]] std::size_t tracking_samples_bytes(const TrackSamples&) noexcept;
[[nodiscard]] std::size_t tracking_frames_bytes(const TrackingFrameTable&) noexcept;
// Versioned packed payloads (explicit fields, never raw struct layout), zstd-compressed.
// Documents carry them as base64 text; decoding takes that text.
[[nodiscard]] std::string tracking_payload_text(std::string_view compressed);
[[nodiscard]] std::string encode_tracking_samples(const TrackSamples&);
[[nodiscard]] std::shared_ptr<const TrackSamples> finish_tracking_samples(TrackSamples);
[[nodiscard]] std::shared_ptr<const TrackSamples> decode_tracking_samples(std::string_view, const TrackingFrameTable&);
[[nodiscard]] std::string encode_tracking_frames(const TrackingFrameTable&);
[[nodiscard]] std::shared_ptr<const TrackingFrameTable> finish_tracking_frames(TrackingFrameTable);
[[nodiscard]] std::shared_ptr<const TrackingFrameTable> decode_tracking_frames(std::string_view);
} // namespace vecto::core
