// Repair of a camera solve's tracks (TRACK-003 T3a-2; motion-tracking.md 11.5): Clean Up, Delete
// Automatic Tracks and Make Manual.
#include "camera_track_enabled_keys.hpp"
#include "camera_track_job.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/video_time_map.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {
std::string count_text(std::size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
} // namespace

std::shared_ptr<const CameraCleanupInputs> TrackingCommands::camera_cleanup_inputs(Uuid tracker_id) const {
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return std::make_shared<const CameraCleanupInputs>();
  const auto kept = kept_automatic_tracks(document, tracker_id, *tracker);
  return std::make_shared<const CameraCleanupInputs>(core::camera_cleanup_inputs(*tracker, kept.linked, kept.corrected));
}
CameraCleanupPlan TrackingCommands::camera_cleanup_preview(Uuid tracker_id, const CameraCleanupSettings& settings) const {
  return camera_cleanup_plan(*camera_cleanup_inputs(tracker_id), settings);
}
bool TrackingCommands::camera_solve_outdated(Uuid tracker_id) const {
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  return tracker && tracker->solve && solve_inputs_digest(tracker_id) != tracker->solve->inputs;
}

ActionResult TrackingCommands::clean_up_camera_tracks(Uuid tracker_id, const CameraCleanupSettings& settings) {
  if ((job_ || camera_job_) && tracker_ == tracker_id) return {false, "Stop the current analysis before cleaning up tracks"};
  if (!valid_camera_cleanup_settings(settings)) return {false, "Invalid Clean Up settings"};
  const auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  if (!current->solve || current->solve->cameras.empty()) return {false, "Clean Up needs a camera solve: run Camera Track or Solve first"};
  // The plan reads the solve's per-observation errors: after the tracks or the solve settings changed
  // they describe other inputs (frames the user just corrected could be turned off). Refused (m3).
  if (camera_solve_outdated(tracker_id)) return {false, "The camera solve is outdated (tracks or solve settings changed): Solve again before Clean Up"};
  const auto* image = document.raster.find_image(document.motion_tracking.footage(current->owner));
  if (!image) return {false, "No footage — place this tracker inside a video"};
  const auto plan = camera_cleanup_plan(*camera_cleanup_inputs(tracker_id), settings);
  if (plan.empty()) { status("Clean Up: nothing matches these thresholds"); return {true, {}}; }
  const auto shown = shown_frames(document, *image, *current, editor_.timeline.active_timeline().fps);
  if (!shown) return {false, "The footage does not show the solved frames on the timeline"};
  const auto animated = tracking_enabled_animation(document, tracker_id);
  auto candidate = document;
  std::size_t skipped{}, disabled_tracks{}, frames{};
  std::vector<std::pair<Uuid, std::uint64_t>> fingerprints;
  for (const auto& entry : plan.disable) {
    const auto* point = current->points.find(entry.id);
    if (!point) continue;
    const auto address = tracking_enabled_address(entry.id);
    const auto* track = document.find_base_animation_track(tracker_id, address);
    // Enabled keys Clean Up alone wrote stay Clean Up's (they protect nothing); keys a user set, moved or
    // deleted keep the track corrected (review M4).
    const bool own = !track || (point->cleanup_keys && tracking_enabled_keys_fingerprint(*track) == point->cleanup_keys);
    const auto keying = key_enabled_off(candidate, document, tracker_id, *point, entry.pts, *shown, animated);
    if (keying == EnabledKeying::disabled) { ++skipped; continue; }
    if (keying == EnabledKeying::nothing) continue;
    if (keying == EnabledKeying::failed) return {false, "Clean Up could not key “" + point->name + "”"};
    if (own)
      if (const auto* keyed = candidate.find_base_animation_track(tracker_id, address)) fingerprints.emplace_back(entry.id, tracking_enabled_keys_fingerprint(*keyed));
    ++disabled_tracks; frames += entry.pts.size();
  }
  if (!fingerprints.empty()) {
    auto tracker = *candidate.motion_tracking.find(tracker_id);
    for (const auto& [id, fingerprint] : fingerprints)
      if (const auto index = tracker.points.index(id)) tracker.points.write(*index).cleanup_keys = fingerprint;
    if (!candidate.motion_tracking.set(tracker)) return {false, "Clean Up could not record its keys"};
  }
  if (!plan.erase.empty()) {
    auto tracker = *candidate.motion_tracking.find(tracker_id);
    if (!tracker.points.erase(plan.erase) || !candidate.motion_tracking.set(tracker)) return {false, "Clean Up could not delete tracks"};
    std::vector<std::uint32_t> removed;
    for (const auto id : plan.erase) removed.push_back(id.handle());
    std::ranges::sort(removed);
    std::vector<Uuid> animation;
    for (const auto& track : candidate.base_animation_tracks())
      if (track.owner == tracker_id)
        if (const auto channel = tracking_channel_of_address(track.property); channel && std::ranges::binary_search(removed, channel->first.handle()))
          animation.push_back(track.id);
    for (const auto id : animation) if (!candidate.delete_animation_track(id)) return {false, "Clean Up could not delete track animation"};
  }
  if (!disabled_tracks && plan.erase.empty()) { status("Clean Up: nothing to change (" + count_text(skipped, "track has", "tracks have") + " disabled Enabled animation)"); return {true, {}}; }
  const auto result = editor_.structural_action("Clean Up Tracks", [&] { editor_.session_.document = std::move(candidate); return true; });
  if (!result.ok) return result;
  std::string text = "Clean Up: " + count_text(frames, "frame", "frames") + " disabled on " + count_text(disabled_tracks, "track", "tracks");
  if (!plan.erase.empty()) text += " · " + count_text(plan.erase.size(), "automatic track deleted", "automatic tracks deleted");
  if (plan.kept_linked) text += " · " + count_text(plan.kept_linked, "linked or corrected automatic track disabled instead", "linked or corrected automatic tracks disabled instead");
  if (plan.kept_corrected) text += " · " + count_text(plan.kept_corrected, "manual or corrected track left on", "manual or corrected tracks left on");
  if (plan.locked) text += " · " + count_text(plan.locked, "locked track skipped", "locked tracks skipped");
  if (skipped) text += " · " + count_text(skipped, "track skipped (its Enabled animation is disabled)", "tracks skipped (their Enabled animation is disabled)");
  status(text + " — Solve (Refine) to re-optimise");
  return result;
}

ActionResult TrackingCommands::delete_automatic_tracks(Uuid tracker_id) {
  if ((job_ || camera_job_) && tracker_ == tracker_id) return {false, "Stop the current analysis before deleting tracks"};
  const auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  // Never silently break a link or drop a correction: tracks something references or the user corrected
  // stay (as on a Camera Track re-run).
  const auto kept = kept_automatic_tracks(document, tracker_id, *current);
  std::vector<Uuid> deleted;
  for (const auto& point : current->points)
    if (point.automatic && !kept.contains(point.id)) deleted.push_back(point.id);
  std::string notes;
  if (!kept.linked.empty()) notes += count_text(kept.linked.size(), "linked automatic track kept", "linked automatic tracks kept");
  if (!kept.corrected.empty())
    notes += (notes.empty() ? "" : " · ") + count_text(kept.corrected.size(), "corrected automatic track kept", "corrected automatic tracks kept");
  if (deleted.empty()) {
    status(notes.empty() ? std::string("No automatic tracks to delete") : "No automatic tracks deleted · " + notes);
    return {true, {}};
  }
  const auto result = erase(tracker_id, deleted);
  if (result.ok) status("Deleted " + count_text(deleted.size(), "automatic track", "automatic tracks") + (notes.empty() ? "" : " · " + notes));
  return result;
}

ActionResult TrackingCommands::make_manual(Uuid tracker_id, const std::vector<Uuid>& tracks) {
  if ((job_ || camera_job_) && tracker_ == tracker_id) return {false, "Stop the current analysis before changing tracks"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  auto tracker = *current;
  const std::unordered_set<Uuid> listed(tracks.begin(), tracks.end());
  std::size_t changed{};
  for (std::size_t i = 0; i < tracker.points.size(); ++i)
    if (tracker.points[i].automatic && listed.contains(tracker.points[i].id)) { tracker.points.write(i).automatic = false; ++changed; }
  if (!changed) { status("The selected tracks are manual already"); return {true, {}}; }
  const auto result = editor_.structural_action(changed == 1 ? "Make Track Manual" : "Make Tracks Manual", [&] { return document.motion_tracking.set(tracker); });
  if (result.ok) status(count_text(changed, "track is manual now", "tracks are manual now") + " (kept by Camera Track and Delete Automatic Tracks)");
  return result;
}
} // namespace vecto::core
