#include "tracking_job.hpp"
#include "vecto/core/playback_cache.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace vecto::core {
std::shared_ptr<const TrackSamples> finish_tracking_lane(const PointTrackIntent& point, const TrackingFrameTable* old_frames,
    const TrackingFrameTable& frames, std::vector<TrackObservation> run, std::vector<TrackCorners> corners) {
  if (run.empty()) return {};
  const bool surface = point.is_surface();
  if (surface && corners.size() != run.size()) throw std::runtime_error("Surface sample corners are incomplete");
  if (!surface) std::ranges::sort(run, {}, [](const auto& x) { return x.frame.pts; });
  else if (!std::ranges::is_sorted(run, {}, [](const auto& x) { return x.frame.pts; })) {
    // A surface's corners follow their samples into time order.
    std::vector<std::size_t> order(run.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::sort(order, {}, [&](std::size_t i) { return run[i].frame.pts; });
    std::vector<TrackObservation> sorted; sorted.reserve(run.size());
    std::vector<TrackCorners> sorted_corners; sorted_corners.reserve(run.size());
    for (const auto i : order) { sorted.push_back(run[i]); sorted_corners.push_back(corners[i]); }
    run = std::move(sorted); corners = std::move(sorted_corners);
  }
  std::vector<TrackObservation> merged;
  std::vector<TrackCorners> merged_corners;
  if (point.samples && old_frames && !point.samples->runs.empty()) {
    // Keys never invalidate samples: a run replaces exactly the frames it re-produced and keeps
    // every other accepted sample as it was (a run that stopped early leaves the rest valid).
    std::vector<TrackCorners> old_corners;
    const auto old = tracking_observations(*old_frames, *point.samples, surface ? &old_corners : nullptr);
    if (surface && old_corners.size() != old.size()) throw std::runtime_error("Surface sample corners are incomplete");
    const auto capacity = old.size() + run.size();
    auto memory = PlaybackCache::instance().reserve(capacity * (sizeof(TrackObservation) + (surface ? sizeof(TrackCorners) : 0)), false);
    if (!memory) throw std::runtime_error("Tracking merge memory budget exhausted");
    merged.reserve(capacity);
    if (surface) merged_corners.reserve(capacity);
    std::size_t i{}, j{};
    while (i < old.size() || j < run.size()) {
      if (j == run.size() || (i < old.size() && old[i].frame.pts < run[j].frame.pts)) {
        if (surface) merged_corners.push_back(old_corners[i]);
        merged.push_back(old[i++]);
      } else {
        if (i < old.size() && old[i].frame.pts == run[j].frame.pts) ++i;
        if (surface) merged_corners.push_back(corners[j]);
        merged.push_back(run[j++]);
      }
    }
  } else { merged = std::move(run); merged_corners = std::move(corners); }
  return finish_tracking_samples(pack_tracking_samples(frames, merged, merged_corners));
}
namespace {
bool blended_by(const PointTrackIntent& point, std::int64_t pts, std::uint64_t stamp, int count) noexcept {
  const auto* produced = tracking_provenance_at(point, pts);
  return produced && produced->blend_key == stamp && produced->blend == count;
}
} // namespace
TrackingBlend blend_tracking_lane(const PointTrackIntent& point, const TrackingFrameTable& frames,
    const std::vector<TrackObservation>& run, const std::vector<TrackCorners>& run_corners, int count, const TrackingLens& lens) {
  TrackingBlend result;
  if (!point.samples || count <= 0 || run.size() < 2) return result;
  const auto key = std::ranges::find(point.anchors, run.front().frame, &TrackingAnchor::frame);
  if (key == point.anchors.end()) return result; // Key Smooth lanes start on a key
  const bool surface = point.is_surface();
  if (surface && run_corners.size() != run.size()) return result;
  std::vector<TrackCorners> corners;
  auto samples = tracking_observations(frames, *point.samples, surface ? &corners : nullptr);
  if (surface && corners.size() != samples.size()) return result;
  // d = 1 .. count - 1 (at d = count the weight is 0: the old sample stays).
  for (std::size_t d = 1; d < run.size() && d < static_cast<std::size_t>(count); ++d) {
    const auto& fresh = run[d];
    if (!fresh.valid || fresh.excluded) break; // a blend lane ends at its first loss
    const auto at = std::ranges::lower_bound(samples, fresh.frame.pts, {}, [](const TrackObservation& o) { return o.frame.pts; });
    if (at == samples.end() || at->frame != fresh.frame || !at->valid || at->excluded) continue;
    if (std::ranges::find(point.anchors, fresh.frame, &TrackingAnchor::frame) != point.anchors.end()) break; // keys never move
    const auto* produced = tracking_provenance_at(point, fresh.frame.pts);
    if (!produced || (produced->blend_key == key->stamp && produced->blend == count)) continue; // already blended toward this key
    const double w = 1 - double(d) / double(count);
    const auto mix = [w](Point old, Point next) { return Point{old.x + w * (next.x - old.x), old.y + w * (next.y - old.y)}; };
    const Point blended = mix(at->position, fresh.position);
    // A surface blends its corners the same way; its position stays their projective centre.
    if (surface) {
      auto& old = corners[std::size_t(at - samples.begin())];
      TrackCorners quad{};
      for (std::size_t c = 0; c < 4; ++c) quad[c] = mix(old[c], run_corners[d][c]);
      if (quad == old) continue;
      old = quad; at->position = surface_centre(quad, lens);
    } else {
      if (blended == at->position) continue;
      at->position = blended;
    }
    auto span = *produced;
    span.begin_pts = fresh.frame.pts; span.end_pts = fresh.frame.end_pts; span.blend_key = key->stamp; span.blend = count;
    result.provenance.push_back(span);
  }
  if (result.provenance.empty()) return result;
  std::ranges::sort(result.provenance, {}, &TrackingProvenance::begin_pts);
  result.samples = finish_tracking_samples(pack_tracking_samples(frames, samples, corners));
  return result;
}
bool tracking_blend_pending(const MotionTrackerIntent& tracker, const PointTrackIntent& point, const TrackingAnchor& key,
    int direction, int count) {
  if (!point.samples || !tracker.frames || count <= 1) return count > 1;
  const auto& table = *tracker.frames;
  const auto ref = table.locate(key.frame);
  const auto* segment = ref ? table.segment(ref->segment) : nullptr;
  if (!segment) return true; // the lane decides on the decoded frames
  // The lead-in lies on the side the run does not go into.
  const auto step = direction < 0 ? 1 : -1;
  for (int d = 1; d < count; ++d) {
    const auto offset = ref->offset + step * d;
    if (offset < segment->first || offset >= segment->end()) break;
    const auto frame = table.frame(*segment, offset);
    if (std::ranges::find(point.anchors, frame, &TrackingAnchor::frame) != point.anchors.end()) break;
    const auto* sample = tracking_sample_at(*point.samples, {segment->id, offset});
    if (!sample) break;
    if (!sample->valid() || sample->excluded()) continue;
    if (!blended_by(point, frame.pts, key.stamp, count)) return true;
  }
  return false;
}
} // namespace vecto::core
