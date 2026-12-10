#include "vecto/core/automation_tracking.hpp"
#include "automation_tracking_support.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/tracking_progress.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

// API-028 (docs/slices/API-028-tracking.md): Motion Trackers and their tracks (authored intent and accepted coverage),
// one track's samples per timeline frame through the consumers' sample read, and the start of a point-tracking run over
// an explicit frame range through TrackingCommands::start (the desktop's tracking timer accepts the finished run).
namespace vecto::core {
namespace {
using namespace tracking_support;

TrackingTrackView track_view(const PointTrackIntent& point) {
  TrackingTrackView view;
  view.id = point.id.text();
  view.name = point.name;
  view.kind = point.is_surface() ? "surface" : "point";
  view.automatic = point.automatic;
  view.enabled = point.enabled;
  view.locked = point.locked;
  view.key_smooth = point.key_smooth;
  view.pattern = {point.pattern.x, point.pattern.y};
  view.search = {point.search.x, point.search.y};
  view.attach = point.attach;
  view.seed = point.seed;
  view.seed_pts = point.seed_frame.pts;
  view.seed_seconds = point.seed_frame.seconds();
  view.keys = point.anchors.size();
  if (point.samples) {
    const auto& summary = point.samples->summary;
    view.samples = summary.samples;
    view.valid = summary.valid;
    view.gaps = summary.gaps;
    view.excluded = summary.excluded;
    view.lost = summary.lost();
    view.first_pts = summary.first_valid;
    view.last_pts = summary.last_valid;
    view.mean_error = summary.mean_error;
  }
  return view;
}
}  // namespace

TrackingDescribeResult AutomationCommands::describe_tracking(std::span<const std::string> targets) const {
  TrackingDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (targets.size() > kTrackingTrackers) {
    result.refusal = refuse("limit_exceeded", "Describe at most 16 trackers");
    return result;
  }
  const auto& document = session.document;
  std::vector<const MotionTrackerIntent*> trackers;
  if (targets.empty()) {
    for (const auto& tracker : document.motion_tracking.all()) {
      if (trackers.size() == kTrackingTrackers) { result.truncated = true; break; }
      trackers.push_back(&tracker);
    }
  } else {
    const auto index = node_index(document);
    for (const auto& name : targets) {
      const auto found = index.find(name);
      const auto* tracker = found == index.end() ? nullptr : tracker_of(document, found->second, true);
      if (found == index.end()) result.refused.push_back({name, {}, "not_found"});
      else if (!tracker) result.refused.push_back({name, {}, "not_tracker"});
      else if (std::ranges::find(trackers, tracker) != trackers.end()) result.refused.push_back({name, {}, "duplicate"});
      else trackers.push_back(tracker);
    }
    if (!result.refused.empty()) {
      result.refusal = refuse("refused_targets", "One or more targets are not Motion Trackers or tracked footage");
      return result;
    }
  }
  std::size_t described{};
  for (const auto* tracker : trackers) {
    TrackingTrackerView view;
    view.id = tracker->owner.text();
    view.name = std::string(document.name_of(tracker->owner));
    view.footage = document.motion_tracking.footage(tracker->owner).text();
    view.algorithm = tracker->algorithm;
    view.status = editor_.tracking.status_text(tracker->owner);
    view.width = tracker->source.width;
    view.height = tracker->source.height;
    view.solved = tracker->solve != nullptr;
    view.masks = tracker->masks.size();
    view.track_count = tracker->points.size();
    for (const auto& point : tracker->points) {
      if (described == kTrackingDescribedTracks) { result.truncated = true; break; }
      view.tracks.push_back(track_view(point));
      ++described;
    }
    result.trackers.push_back(std::move(view));
  }
  return result;
}

TrackingSamplesResult AutomationCommands::tracking_samples(const std::string& tracker_id, const std::string& track_id,
                                                           std::int32_t first, std::int32_t last) const {
  TrackingSamplesResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (first > last || static_cast<std::int64_t>(last) - first + 1 > static_cast<std::int64_t>(kTrackingSampleFrames)) {
    result.refusal = refuse("limit_exceeded", "Read 1 to 240 frames with first <= last");
    return result;
  }
  const auto& document = session.document;
  const auto id = node(document, tracker_id);
  const auto* tracker = id ? tracker_of(document, *id, false) : nullptr;
  if (!tracker) { result.refusal = refuse(id ? "not_tracker" : "not_found", "Name a Motion Tracker"); return result; }
  std::vector<PropertyTargetRefusal> refused;
  const auto tracks = tracks_of(*tracker, std::span(&track_id, 1), refused);
  if (tracks.empty()) { result.refusal = refuse("not_found", "Name a track of the tracker"); return result; }
  const auto* point = tracker->points.find(tracks.front());
  const auto* image = document.raster.find_image(document.motion_tracking.footage(tracker->owner));
  const auto exclusion = editor_.tracking.exclusion(tracker->owner);
  const auto* enabled = exclusion ? exclusion->times(point->id) : nullptr;
  const auto cadence = image && image->video_source ? image->video_source->cadence(false) : nullptr;
  const double fps = editor_.timeline.active_timeline().fps;
  for (auto frame = first; frame <= last; ++frame) {
    TrackingSampleView view;
    view.frame = frame;
    if (image && image->video) {
      const auto sample = video_frame_correspondence(document, *image, frame / fps, cadence.get());
      if (sample.active) {
        view.source_seconds = sample.source;
        TrackCorners corners{};
        if (const auto observed = tracking_sample(*tracker, *point, sample.source, enabled, point->is_surface() ? &corners : nullptr)) {
          view.position = observed->position;
          if (point->is_surface()) view.corners = corners;
        }
      }
    }
    result.frames.push_back(view);
  }
  return result;
}

TrackingRunReceipt AutomationCommands::start_tracking(const AutomationState& expected, const TrackingRunRequest& request) {
  TrackingRunReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  auto& tracking = editor_.tracking;
  if (!tracking.available()) return finish(refuse("unavailable", tracking.unavailable_reason()));
  if (tracking.progress().running || tracking.camera_running() || tracking.armed_footage())
    return finish(refuse("busy", "Tracking analysis or a tracking pick mode is active; stop it first"));
  if (request.tracks.size() > kTrackingTracks) return finish(refuse("limit_exceeded", "Run at most 64 tracks"));
  if (std::llabs(static_cast<long long>(request.last) - request.first) + 1 > static_cast<long long>(kTrackingRunFrames))
    return finish(refuse("limit_exceeded", "Track a range of at most 3600 frames"));
  const auto& document = editor_.session_.document;
  const auto id = node(document, request.tracker);
  const auto* tracker = id ? tracker_of(document, *id, false) : nullptr;
  if (!tracker) {
    receipt.refused.push_back({request.tracker, {}, id ? "not_tracker" : "not_found"});
    return finish(refuse("refused_targets", "Name a Motion Tracker; nothing changed"));
  }
  const auto tracks = tracks_of(*tracker, request.tracks, receipt.refused);
  if (document.effective_lock(tracker->owner, LockScope::full_branch))
    receipt.refused.push_back({request.tracker, {}, "locked"});
  for (const auto& track : tracks)
    if (tracker->points.find(track)->locked) receipt.refused.push_back({std::string(track.text()), {}, "locked"});
  if (!receipt.refused.empty()) return finish(refuse("refused_targets", "One or more tracks cannot run; nothing changed"));
  const auto [begin, end] = playback_range(editor_);
  if (std::min(request.first, request.last) < begin || std::max(request.first, request.last) > end)
    return finish(refuse("out_of_range", "Track inside the playback range " + std::to_string(begin) + ".." + std::to_string(end)));
  const auto* image = document.raster.find_image(document.motion_tracking.footage(tracker->owner));
  if (!image) return finish(refuse("not_eligible", "The tracker has no footage"));
  const auto plate = plate_at(editor_, *image, request.first);
  if (plate.refusal) return finish(plate.refusal);
  const auto owner = tracker->owner;
  // The explicit tracks are the run's transient track selection for this command only (none: the native rule).
  const auto saved = tracking.selected_tracks(owner);
  tracking.select_tracks(owner, tracks);
  const auto started = tracking.start(owner, TrackingCommands::RunRange{request.first, request.last, plate.plate->frame});
  tracking.select_tracks(owner, saved);
  if (!started.ok) return finish(refuse("operation_failed", started.message));
  receipt.tracker = owner;
  for (const auto& track : tracking.progress().tracks) receipt.tracks.emplace_back(track.text());
  receipt.message = tracking.progress().message;
  return finish();
}
}  // namespace vecto::core
