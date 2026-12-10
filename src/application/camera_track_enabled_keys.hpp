#pragma once
// Enabled keys on a track's observations (TRACK-003 T3a-2 Clean Up; TRACK-004 T4c repair actions; spec 11.5):
// the one keying routine that turns a track's Enabled off on chosen source frames, nondestructively (Step keys on
// the timeline frames that show those frames; the samples are never edited, turning Enabled on restores them).
#include "vecto/core/animation.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {
class Document;
struct ImageIntent;
struct MotionTrackerIntent;
struct PointTrackIntent;
// Timeline frames (first, last) showing each tracked source frame (by PTS) over the footage's span
// (retime, trim and cadence): Enabled keys go on the timeline frames that show a frame.
struct ShownFrames final {
  std::unordered_map<std::int64_t, std::pair<std::int32_t, std::int32_t>> by_pts;
  std::int32_t first{}, last{-1};
};
[[nodiscard]] std::optional<ShownFrames> shown_frames(const Document&, const ImageIntent&, const MotionTrackerIntent&, double fps);
// Turns `point`'s Enabled off on the timeline frames showing `pts` (source PTS, any order), as maximal runs: an
// off key on each run's first frame (and on keys inside it), and the value shown before and after each run keyed
// back, so Step keys hold exactly the run. Writes into `candidate` (a copy of `document`).
enum class EnabledKeying : std::uint8_t {
  keyed,     // keys written
  nothing,   // no timeline frame shows those frames
  disabled,  // the track's Enabled animation is disabled: keys would change nothing (skipped)
  failed,    // the document refused the keys
};
[[nodiscard]] EnabledKeying key_enabled_off(Document& candidate, const Document& document, Uuid tracker, const PointTrackIntent&,
                                            std::span<const std::int64_t> pts, const ShownFrames&, const TrackingEnabledAnimation&);
} // namespace vecto::core
