#include "vecto/core/automation_tracking_calibration.hpp"
#include "automation_tracking_support.hpp"
#include "lens_calibration_job.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "vecto/core/video_intent.hpp"

#include <algorithm>

// API-045 (docs/slices/API-045-tracking-solve.md): Lens Calibration through automation. The scan and fit are the
// dialog's own jobs (LensCalibrationScanJob, select_calibration_frames with automatic uses, lens_calibration_problem,
// LensCalibrationFitJob); nothing touches the document until Apply, which is TrackingCommands::apply_measured_lens with
// the dialog's label.
namespace vecto::core {
using namespace tracking_support;

struct TrackingCalibrationRun::State final {
  std::unique_ptr<LensCalibrationScanJob> scan;
  std::unique_ptr<LensCalibrationFitJob> fit;
  LensModelKind model{};
  CalibrationLocks locks;
  CalibrationTarget target;
  Snapshot last;
  bool stopping{};
};

TrackingCalibrationRun::TrackingCalibrationRun(std::unique_ptr<State> state) : state_(std::move(state)) {}
TrackingCalibrationRun::~TrackingCalibrationRun() = default;

void TrackingCalibrationRun::stop() noexcept {
  state_->stopping = true;
  if (state_->scan) state_->scan->stop();
  if (state_->fit) state_->fit->stop();
}

TrackingCalibrationRun::Snapshot TrackingCalibrationRun::poll() {
  auto& s = *state_;
  if (s.last.finished) return s.last;
  const auto finish = [&](std::string error, bool stopped) {
    s.last.finished = true;
    s.last.stopped = stopped;
    s.last.error = std::move(error);
    s.last.phase = "finished";
    s.scan.reset();
    s.fit.reset();
    return s.last;
  };
  if (s.scan) {
    const auto scanned = s.scan->snapshot();
    s.last.examined = scanned.examined;
    s.last.total = scanned.total;
    s.last.found = scanned.found;
    if (!scanned.finished) return s.last;
    if (s.stopping || scanned.stopped) return finish("Stopped — nothing changed", true);
    if (!scanned.error.empty() || !scanned.scan) return finish(scanned.error.empty() ? "The scan produced no result" : scanned.error, false);
    const auto& scan = *scanned.scan;
    s.last.width = scan.width;
    s.last.height = scan.height;
    const std::vector<CalibrationFrameUse> uses(scan.detections.size(), CalibrationFrameUse::automatic);
    const auto roles = select_calibration_frames(scan, uses);
    s.last.frames = static_cast<std::size_t>(std::ranges::count(roles, CalibrationFrameRole::calibrate));
    if (s.last.frames < kCalibrationMinFrames)
      return finish("The target was found on " + std::to_string(scan.detections.size()) + " frames; calibration needs at least " +
                    std::to_string(kCalibrationMinFrames) + " usable views", false);
    try {
      auto problem = lens_calibration_problem(scan, roles, s.model, s.locks);
      problem.target.spacing = s.target.spacing;
      s.fit = std::make_unique<LensCalibrationFitJob>(std::move(problem));
    } catch (const std::exception& error) { return finish(error.what(), false); }
    s.scan.reset();
    s.last.phase = "fit";
    return s.last;
  }
  if (!s.fit) return finish("The calibration did not start", false);
  const auto fitted = s.fit->snapshot();
  if (!fitted.finished) return s.last;
  if (s.stopping || fitted.stopped) return finish("Stopped — nothing changed", true);
  s.last.result = fitted.result;
  return finish(fitted.error.empty() && !fitted.result ? "The calibration produced no result" : fitted.error, false);
}

TrackingCalibrationStart AutomationCommands::start_lens_calibration(const AutomationState& expected,
                                                                    const TrackingCalibrationRequest& request) {
  TrackingCalibrationStart start;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    start.refusal = std::move(refusal);
    start.state = state();
    return start;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  auto& tracking = editor_.tracking;
  if (!tracking.available()) return finish(refuse("unavailable", tracking.unavailable_reason()));
  const auto& document = editor_.session_.document;
  const auto id = node(document, request.tracker);
  const auto* tracker = id ? tracker_of(document, *id, false) : nullptr;
  if (!tracker) start.refused.push_back({request.tracker, {}, id ? "not_tracker" : "not_found"});
  else if (document.effective_lock(tracker->owner, LockScope::full_branch)) start.refused.push_back({request.tracker, {}, "locked"});
  const auto clip = node(document, request.clip);
  const auto* image = clip ? document.raster.find_image(*clip) : nullptr;
  if (!clip) start.refused.push_back({request.clip, {}, "not_found"});
  else if (!image || !image->video) start.refused.push_back({request.clip, {}, "not_eligible"});
  if (!valid_calibration_target(request.target)) start.refused.push_back({{}, "target", "invalid_value"});
  if (!start.refused.empty()) return finish(refuse("refused_targets", "Name a Motion Tracker, a video clip and a valid target"));
  if (!image->video_source) return finish(refuse("not_ready", "The calibration clip is still loading"));
  if (request.apply && (!tracker->source.width || !tracker->source.height))
    return finish(refuse("operation_failed", "Place a track first: the lens is calibrated against the footage frame"));
  LensCalibrationScanRequest scan;
  scan.target = request.target;
  scan.clip = {image->video_source, image->video->frames_per_second, image->video->source_in, video_source_out(*image->video),
               std::string(document.name_of(*clip))};
  auto state = std::make_unique<TrackingCalibrationRun::State>();
  state->model = request.model;
  state->locks = request.locks;
  state->target = request.target;
  try {
    state->scan = std::make_unique<LensCalibrationScanJob>(std::move(scan));
  } catch (const std::exception& error) { return finish(refuse("unavailable", error.what())); }
  start.run = std::make_shared<TrackingCalibrationRun>(std::move(state));
  start.run->tracker = tracker->owner;
  start.run->apply = request.apply;
  return finish();
}

TrackingEditReceipt AutomationCommands::apply_lens_calibration(const TrackingCalibrationRun& run,
                                                               const TrackingCalibrationSnapshot& snapshot) {
  TrackingEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  auto& session = editor_.session_;
  if (!session.document_open) return finish(refuse("document_closed", "No document is open"));
  if (!snapshot.result || snapshot.result->outcome != CalibrationOutcome::calibrated || !snapshot.result->lens.known)
    return finish(refuse("operation_failed", snapshot.result ? snapshot.result->message : "No calibration to apply"));
  if (!session.document.motion_tracking.find(run.tracker))
    return finish(refuse("stale_context", "The Motion Tracker was removed while the calibration ran"));
  auto& tracking = editor_.tracking;
  if (tracking.progress().running || tracking.camera_running())
    return finish(refuse("busy", "Tracking analysis is running; the calibration was not applied"));
  const auto history = session.history_revision;
  const auto applied = tracking.apply_measured_lens(run.tracker, snapshot.result->lens, snapshot.width, snapshot.height,
                                                    "Apply Lens Calibration");
  if (!applied.ok) return finish(refuse("operation_failed", applied.message));
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  if (receipt.history_recorded) receipt.label = "Apply Lens Calibration";
  return finish();
}
}  // namespace vecto::core
