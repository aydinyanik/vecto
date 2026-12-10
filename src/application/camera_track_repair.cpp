// The error inspector's repair actions (TRACK-004 T4c; motion-tracking.md 11.5): disable an observation, a
// track's bad run or a track from a frame to its end (Step keys on Enabled through Clean Up's keying routine), the playhead on a
// solved frame, and the timeline frames the solved frames show.
#include "camera_track_enabled_keys.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <algorithm>
#include <iterator>
#include <unordered_set>

namespace vecto::core {
namespace {
std::string count_text(std::size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
// The tracker's table frame starting at `pts`.
std::optional<SourceFrameId> table_frame(const TrackingFrameTable& frames, std::int64_t pts) {
  for (const auto& segment : frames.segments) {
    if (segment->frames.empty() || pts < segment->frames.front().pts || pts > segment->frames.back().pts) continue;
    const auto at = std::ranges::lower_bound(segment->frames, pts, {}, [](const TrackingFrameSpan& f) { return f.pts; });
    if (at != segment->frames.end() && at->pts == pts) return frames.frame(*segment, segment->first + std::int32_t(at - segment->frames.begin()));
  }
  return std::nullopt;
}
// The table's frames from `pts` through the track's last valid sample (none: no valid sample from there on).
std::vector<std::int64_t> frames_to_end(const TrackingFrameTable& frames, const PointTrackIntent& point, std::int64_t pts) {
  std::vector<std::int64_t> result;
  if (!point.samples) return result;
  std::optional<std::int64_t> last;
  for (const auto& o : tracking_observations(frames, *point.samples)) if (o.valid && o.frame.pts >= pts) last = o.frame.pts;
  if (!last) return result;
  for (const auto& segment : frames.segments)
    for (const auto& span : segment->frames) if (span.pts >= pts && span.pts <= *last) result.push_back(span.pts);
  std::ranges::sort(result);
  return result;
}
// The track's bad run through the solved frame `pts`: its contiguous solved observations above the solve's high
// threshold, in both directions (none when its observation there is not above it).
std::vector<std::int64_t> bad_run(const CameraSolve& solve, Uuid track, std::int64_t pts) {
  std::vector<std::int64_t> result;
  const auto* record = solved_track(solve, track);
  const auto* camera = solved_camera_at(solve, pts);
  if (!record || !camera) return result;
  const auto index = std::uint32_t(camera - solve.cameras.data());
  const auto& observations = record->observations;
  const auto at = std::ranges::find(observations, index, &SolvedObservation::camera);
  const auto high = float(camera_solve_high_error(solve));
  if (at == observations.end() || !(at->error > high)) return result;
  auto first = at, last = at;
  while (first != observations.begin() && std::prev(first)->error > high) --first;
  while (std::next(last) != observations.end() && std::next(last)->error > high) ++last;
  for (auto o = first; o <= last; ++o) result.push_back(solve.cameras[o->camera].pts);
  return result;
}
} // namespace

ActionResult TrackingCommands::disable_observations(Uuid tracker_id, const std::vector<Uuid>& tracks, std::int64_t pts, DisableExtent extent) {
  const bool to_end = extent == DisableExtent::to_end, run = extent == DisableExtent::bad_run;
  if ((job_ || camera_job_) && tracker_ == tracker_id) return {false, "Stop the current analysis before changing tracks"};
  const auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  if (tracks.empty()) return {false, "Select the tracks whose observations to disable"};
  if (!current->frames || !table_frame(*current->frames, pts)) return {false, "That frame is not one of the tracker's frames"};
  if (run && (!current->solve || !solved_camera_at(*current->solve, pts))) return {false, "Disable Bad Run needs a solved frame of the accepted solve"};
  const auto* image = document.raster.find_image(document.motion_tracking.footage(current->owner));
  if (!image) return {false, "No footage — place this tracker inside a video"};
  const auto shown = shown_frames(document, *image, *current, editor_.timeline.active_timeline().fps);
  if (!shown || !shown->by_pts.contains(pts)) return {false, "The footage does not show that frame on the timeline"};
  // Repairs may accumulate before the next solve: an outdated solve is no reason to refuse them (unlike
  // Clean Up, whose thresholds read the solve's errors of the current inputs).
  const auto animated = tracking_enabled_animation(document, tracker_id);
  auto candidate = document;
  std::size_t keyed{}, locked{}, skipped{}, frames{}, fine{};
  std::unordered_set<Uuid> seen;
  for (const auto id : tracks) {
    const auto* point = current->points.find(id);
    if (!point || point->is_surface() || !seen.insert(id).second) continue;
    if (point->locked) { ++locked; continue; }
    const auto pts_list = to_end ? frames_to_end(*current->frames, *point, pts) : run ? bad_run(*current->solve, id, pts) : std::vector<std::int64_t>{pts};
    if (pts_list.empty()) { fine += run; continue; }
    const auto keying = key_enabled_off(candidate, document, tracker_id, *point, pts_list, *shown, animated);
    if (keying == EnabledKeying::failed) return {false, "Could not key the Enabled of “" + point->name + "”"};
    if (keying == EnabledKeying::disabled) { ++skipped; continue; }
    if (keying == EnabledKeying::keyed) { ++keyed; frames += pts_list.size(); }
  }
  std::string notes;
  if (locked) notes += " · " + count_text(locked, "locked track skipped", "locked tracks skipped");
  if (skipped) notes += " · " + count_text(skipped, "track skipped (its Enabled animation is disabled)", "tracks skipped (their Enabled animation is disabled)");
  if (fine) notes += " · " + count_text(fine, "track not above the high threshold here", "tracks not above the high threshold here");
  if (!keyed) {
    if (locked && !skipped) return {false, "Locked tracks are never changed: nothing disabled"};
    status("Nothing to disable" + notes);
    return {true, {}};
  }
  const auto label = to_end ? std::string(keyed == 1 ? "Disable Track to End" : "Disable Tracks to End")
                    : run ? std::string(keyed == 1 ? "Disable Bad Run" : "Disable Bad Runs")
                          : std::string(keyed == 1 ? "Disable Observation" : "Disable Observations");
  const auto result = editor_.structural_action(label, [&] { editor_.session_.document = std::move(candidate); return true; });
  if (!result.ok) return result;
  const auto spread = " (" + count_text(frames, "frame", "frames") + ")";
  status((to_end ? "Disabled " + count_text(keyed, "track", "tracks") + " to the end" + spread
                 : run ? "Disabled the bad runs of " + count_text(keyed, "track", "tracks") + spread
                       : "Disabled " + count_text(keyed, "observation", "observations")) + notes + " — Refine to re-solve");
  return result;
}

ActionResult TrackingCommands::go_to_solved_frame(Uuid tracker_id, std::int64_t pts) {
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  if (!tracker || !tracker->frames) return {false, "Select a Motion Tracker"};
  const auto frame = table_frame(*tracker->frames, pts);
  if (!frame) return {false, "That frame is not one of the tracker's frames"};
  return go_to_source(tracker_id, *frame);
}

std::vector<std::int32_t> TrackingCommands::solved_timeline_frames(Uuid tracker_id) const {
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker || !tracker->solve) return {};
  std::vector<std::int32_t> result(tracker->solve->cameras.size(), -1);
  const auto* image = document.raster.find_image(document.motion_tracking.footage(tracker->owner));
  const auto shown = image ? shown_frames(document, *image, *tracker, editor_.timeline.active_timeline().fps) : std::nullopt;
  if (!shown) return result;
  for (std::size_t c = 0; c < result.size(); ++c)
    if (const auto at = shown->by_pts.find(tracker->solve->cameras[c].pts); at != shown->by_pts.end()) result[c] = at->second.first;
  return result;
}
} // namespace vecto::core
