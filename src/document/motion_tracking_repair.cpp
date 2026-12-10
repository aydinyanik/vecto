#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include <algorithm>
#include <limits>

// Repair queries over a track's accepted samples: problem navigation, loss resumption,
// bounded retrack intervals and per-span provenance.
namespace vecto::core {
namespace {
bool same_settings(const TrackingProvenance& a, const TrackingProvenance& b) noexcept {
  return a.pattern == b.pattern && a.search == b.search && a.reference_pts == b.reference_pts && a.reacquired == b.reacquired &&
      a.keys == b.keys && a.key_smooth == b.key_smooth && a.reacquired_pts == b.reacquired_pts && a.blend_key == b.blend_key &&
      a.blend == b.blend && a.masks == b.masks && a.lens == b.lens;
}
// Excluded: stored as excluded, or the track's Enabled is off there now (the consumers' rule).
bool off(const PointTrackIntent& point, const TrackObservation& o, const TrackingEnabledTimes* enabled) noexcept {
  return o.excluded || tracking_excluded(point, enabled, o.frame);
}
// A lost sample (excluded frames are the user's choice, never a problem) or one older than a key.
bool problem(const PointTrackIntent& point, const TrackObservation& o, bool older, const TrackingEnabledTimes* enabled,
    const TrackingAnalysisInputs* inputs) noexcept {
  if (off(point, o, enabled)) return false;
  return o.valid ? older && tracking_older(point, o, enabled, inputs) : true;
}
auto at_or_after(const std::vector<TrackObservation>& samples, std::int64_t pts) {
  return std::ranges::lower_bound(samples, pts, {}, [](const TrackObservation& o) { return o.frame.pts; });
}
// Index of the lost sample the marker shows at `seconds` (its own or a held loss).
std::optional<std::size_t> shown_loss(const MotionTrackerIntent& tracker, const PointTrackIntent& point,
    const std::vector<TrackObservation>& samples, double seconds) {
  const auto marker = tracking_marker_sample(tracker, point, seconds);
  if (!marker || marker->valid) return std::nullopt;
  const auto at = at_or_after(samples, marker->frame.pts);
  if (at == samples.end() || at->frame.pts != marker->frame.pts) return std::nullopt;
  return static_cast<std::size_t>(at - samples.begin());
}
// The first lost sample of the loss containing `index`, in its tracking direction.
std::size_t loss_begin(const std::vector<TrackObservation>& samples, std::size_t index) noexcept {
  if (samples[index].backward)
    while (index + 1 < samples.size() && !samples[index + 1].valid && samples[index + 1].backward) ++index;
  else
    while (index > 0 && !samples[index - 1].valid && !samples[index - 1].backward) --index;
  return index;
}
} // namespace
void add_tracking_provenance(std::vector<TrackingProvenance>& entries, const TrackingProvenance& value) {
  if (value.end_pts <= value.begin_pts) return;
  std::vector<TrackingProvenance> kept;
  kept.reserve(entries.size() + 2);
  bool inserted{};
  const auto push = [&](const TrackingProvenance& entry) {
    if (!kept.empty() && kept.back().end_pts == entry.begin_pts && same_settings(kept.back(), entry)) kept.back().end_pts = entry.end_pts;
    else kept.push_back(entry);
  };
  for (const auto& entry : entries) {
    if (!inserted && entry.begin_pts >= value.begin_pts) { push(value); inserted = true; }
    if (entry.end_pts <= value.begin_pts || entry.begin_pts >= value.end_pts) { push(entry); continue; }
    if (entry.begin_pts < value.begin_pts) { auto head = entry; head.end_pts = value.begin_pts; push(head); }
    if (!inserted) { push(value); inserted = true; }
    if (entry.end_pts > value.end_pts) { auto tail = entry; tail.begin_pts = value.end_pts; push(tail); }
  }
  if (!inserted) push(value);
  entries = std::move(kept);
}
std::optional<TrackObservation> tracking_first_problem(const MotionTrackerIntent& tracker, const PointTrackIntent& point,
    const TrackingEnabledTimes* enabled, const TrackingAnalysisInputs* inputs) {
  if (!point.samples || !tracker.frames) return std::nullopt;
  const auto& summary = point.samples->summary;
  const bool older = tracking_may_be_older(point, inputs);
  // Enabled only ever removes problems: no stored loss and no later key means none.
  if (summary.valid + summary.excluded == summary.samples && !older) return std::nullopt;
  const auto samples = tracking_observations(tracker, point);
  // Lost frames first, then samples older than a key.
  for (const auto& o : samples) if (!o.valid && !off(point, o, enabled)) return o;
  if (older) for (const auto& o : samples) if (tracking_older(point, o, enabled, inputs)) return o;
  return std::nullopt;
}
std::optional<TrackObservation> tracking_loss_start(const MotionTrackerIntent& tracker, const PointTrackIntent& point, double seconds) {
  if (!point.samples || !tracker.frames) return std::nullopt;
  const auto samples = tracking_observations(tracker, point);
  const auto index = shown_loss(tracker, point, samples, seconds);
  if (!index) return std::nullopt;
  return samples[loss_begin(samples, *index)];
}
std::optional<TrackObservation> tracking_resume_sample(const MotionTrackerIntent& tracker, const PointTrackIntent& point,
    double seconds, int direction) {
  if (!point.samples || !tracker.frames) return std::nullopt;
  const auto samples = tracking_observations(tracker, point);
  const auto index = shown_loss(tracker, point, samples, seconds);
  if (!index || samples[*index].backward != (direction < 0)) return std::nullopt;
  const auto begin = loss_begin(samples, *index);
  // The valid sample the loss followed, in the tracking direction.
  const auto before = direction > 0 ? (begin > 0 ? std::optional{begin - 1} : std::nullopt) :
      (begin + 1 < samples.size() ? std::optional{begin + 1} : std::nullopt);
  if (!before || !samples[*before].valid) return std::nullopt;
  return samples[*before];
}
std::vector<TrackingRetrackInterval> tracking_retrack_intervals(const MotionTrackerIntent& tracker, const PointTrackIntent& point,
    const TrackingEnabledTimes* enabled, const TrackingAnalysisInputs* inputs) {
  std::vector<TrackingRetrackInterval> result;
  if (!point.samples || !tracker.frames || point.anchors.empty()) return result;
  const auto samples = tracking_observations(tracker, point);
  const bool older = tracking_may_be_older(point, inputs);
  const auto bad = [&](const TrackObservation& o) { return problem(point, o, older, enabled, inputs); };
  for (std::size_t a = 0; a < point.anchors.size(); ++a) {
    const auto& anchor = point.anchors[a];
    // A key on a frame where Enabled is off starts nothing (a lane never starts there).
    if (tracking_excluded(point, enabled, anchor.frame)) continue;
    const auto next = a + 1 < point.anchors.size() ? point.anchors[a + 1].frame.pts : std::numeric_limits<std::int64_t>::max();
    const auto previous = a > 0 ? point.anchors[a - 1].frame.pts : std::numeric_limits<std::int64_t>::min();
    // Beyond the adjacent problems, a run from this key re-produces the samples of its direction
    // there that are older than a key, and the lost ones its path produced before it was set.
    const auto stale = [&](const TrackObservation& o, int direction) {
      if (o.backward != (direction < 0)) return false;
      if (o.valid) return older && tracking_older(point, o, enabled, inputs);
      // A loss produced before this key, or under other analysis inputs (a mask may now remove its occluder).
      const auto* produced = tracking_provenance_at(point, o.frame.pts);
      const bool other_inputs = produced && inputs && (produced->masks != inputs->masks || produced->lens != inputs->lens);
      return produced && (produced->keys < anchor.stamp || other_inputs) && !tracking_key_off_path(*produced, anchor.frame.pts, o.backward);
    };
    // Walks from the key: the adjacent problem samples, then the last stale sample before the next
    // key (excluded frames neither end nor extend it).
    const auto reach = [&](auto begin, auto end, int direction) {
      std::optional<std::int64_t> last;
      bool adjacent = true;
      for (auto at = begin; at != end; ++at) {
        const auto& o = *at;
        if (direction > 0 ? o.frame.pts >= next : o.frame.pts <= previous) break;
        if (off(point, o, enabled)) continue;
        if (adjacent && bad(o)) { last = o.frame.pts; continue; }
        adjacent = false;
        if (stale(o, direction)) last = o.frame.pts;
      }
      return last;
    };
    const auto at = at_or_after(samples, anchor.frame.pts);
    // The anchor's own sample is re-produced (at the anchor position) when it is a problem.
    const bool own = at != samples.end() && at->frame.pts == anchor.frame.pts && bad(*at);
    const auto forward = at != samples.end() && at->frame.pts == anchor.frame.pts ? std::next(at) : at;
    const auto last = reach(forward, samples.end(), 1);
    const auto first = reach(std::make_reverse_iterator(at), samples.rend(), -1);
    if (last || (own && !first)) result.push_back({anchor.frame, 1, last.value_or(anchor.frame.pts)});
    if (first) result.push_back({anchor.frame, -1, *first});
  }
  return result;
}
} // namespace vecto::core
