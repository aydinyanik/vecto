#include "vecto/core/automation_tracking_solve.hpp"
#include "automation_tracking_support.hpp"
#include "tracking_auto_masks.hpp"
#include "vecto/core/camera_solver.hpp"
#include "vecto/core/tracking_masks.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"

#include <algorithm>
#include <tuple>

// API-045 (docs/slices/API-045-tracking-solve.md): one Motion Tracker's analysis inputs and accepted camera solve, read
// side-effect free, and the start of Camera Track / Solve / Refine through TrackingCommands (the desktop's tracking timer
// accepts the finished run as one step, exactly as after the Tracker tab's buttons).
namespace vecto::core {
using namespace tracking_support;

TrackingSolveDescribeResult AutomationCommands::describe_tracking_solve(const std::string& tracker_id, std::size_t cameras,
                                                                        std::size_t landmarks) const {
  TrackingSolveDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  const auto& document = session.document;
  const auto id = node(document, tracker_id);
  const auto* tracker = id ? tracker_of(document, *id, true) : nullptr;
  if (!tracker) { result.refusal = refuse(id ? "not_tracker" : "not_found", "Name a Motion Tracker or its footage"); return result; }
  const auto owner = tracker->owner;
  const auto& tracking = editor_.tracking;
  result.tracker = owner.text();
  result.solve_status = tracking.solve_status(owner);
  result.scene_status = tracking.scene_status(owner);
  result.solved_camera = tracking.solved_camera(owner).text();
  if (!tracker->layer_3d.empty()) result.layer_3d = tracker->layer_3d.text();
  result.settings = tracker->solve_settings;
  result.auto_masks = tracker->auto_masks;
  // Off still says whether the models are installed (what choosing a mode would need).
  result.auto_masks_unavailable = tracking_auto_masks_unavailable(
      tracker->auto_masks == TrackingAutoMasks::off ? TrackingAutoMasks::subjects_and_sky : tracker->auto_masks);
  result.dense = tracker->dense;
  result.lens = tracker->lens;
  for (const auto& mask : tracker->masks)
    result.masks.emplace_back(std::string(mask.shape.text()), std::string(tracking_mask_mode_name(mask.mode)));
  result.scene = tracker->scene;
  result.running = tracking.camera_running() && tracking.progress().tracker == owner;
  result.dense_running = tracking.dense_running() && tracking.progress().tracker == owner;
  for (const auto& point : tracker->points)
    if (point.is_surface())
      result.surfaces.push_back({std::string(point.id.text()), point.name, std::string(surface_model_name(point.surface->model)),
                                 point.surface->region, point.surface->exclusion});
  if (!tracker->solve) return result;
  const auto& solve = *tracker->solve;
  TrackingSolveView view;
  view.revision = solve.revision;
  view.outcome = camera_solve_outcome_name(solve.outcome);
  view.mode = camera_solve_mode_name(solve.settings.mode);
  view.message = solve.message;
  view.outdated = tracking.camera_solve_outdated(owner);
  view.lens_supplied = solve.lens_supplied;
  view.refined = solve.diagnostics.refined;
  view.lens = solve.lens;
  view.diagnostics = solve.diagnostics;
  view.scene_scale = solve.scene_scale;
  view.scene_origin = solve.scene_origin;
  view.unsolved = solve.unsolved.size();
  view.camera_count = solve.cameras.size();
  view.landmark_count = solve.tracks.size();
  const auto frames = tracking.solved_timeline_frames(owner);
  for (auto i = cameras; i < solve.cameras.size(); ++i) {
    if (view.cameras.size() == kTrackingSolveCameras) { result.truncated = true; break; }
    const auto& camera = solve.cameras[i];
    view.cameras.push_back({camera.pts, i < frames.size() ? frames[i] : -1, camera.center, camera.rotation, camera.error,
                            camera.coverage, camera.observations});
  }
  for (auto i = landmarks; i < solve.tracks.size(); ++i) {
    if (view.landmarks.size() == kTrackingSolveLandmarks) { result.truncated = true; break; }
    const auto& track = solve.tracks[i];
    const auto* point = tracker->points.find(track.track);
    view.landmarks.push_back({std::string(track.track.text()), point ? point->name : std::string{},
                              std::string(solved_track_state_name(track.state)), track.position, track.error,
                              track.max_error, track.manual});
  }
  result.solve = std::move(view);
  return result;
}

TrackingRunReceipt AutomationCommands::start_camera_solve(const AutomationState& expected, const TrackingCameraRequest& request) {
  TrackingRunReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  auto& tracking = editor_.tracking;
  if (!tracking.available()) return finish(refuse("unavailable", tracking.unavailable_reason()));
  // A Dense Point Cloud reads the accepted solve; it needs no solver of its own.
  const bool dense = request.action == TrackingCameraAction::dense_cloud;
  if (!dense && !camera_solver_available()) {
    return finish(refuse("unavailable", "Camera solving is not available in this build"));
  }
  if (tracking.progress().running || tracking.camera_running() || tracking.armed_footage())
    return finish(refuse("busy", "Tracking analysis or a tracking pick mode is active; stop it first"));
  const auto& document = editor_.session_.document;
  const auto id = node(document, request.tracker);
  const auto* tracker = id ? tracker_of(document, *id, false) : nullptr;
  if (!tracker) {
    receipt.refused.push_back({request.tracker, {}, id ? "not_tracker" : "not_found"});
    return finish(refuse("refused_targets", "Name a Motion Tracker; nothing changed"));
  }
  if (document.effective_lock(tracker->owner, LockScope::full_branch)) {
    receipt.refused.push_back({request.tracker, {}, "locked"});
    return finish(refuse("refused_targets", "The Motion Tracker is locked; nothing changed"));
  }
  const auto owner = tracker->owner;
  ActionResult started;
  switch (request.action) {
    case TrackingCameraAction::track: started = tracking.camera_track(owner); break;
    case TrackingCameraAction::solve: started = tracking.solve_camera(owner, false); break;
    case TrackingCameraAction::refine: started = tracking.solve_camera(owner, true); break;
    case TrackingCameraAction::dense_cloud: started = tracking.dense_point_cloud(owner); break;
  }
  if (!started.ok) return finish(refuse("operation_failed", started.message));
  receipt.tracker = owner;
  receipt.message = tracking.progress().message;
  std::tie(receipt.first, receipt.last) = playback_range(editor_);
  return finish();
}
}  // namespace vecto::core
