#include "automation_tracking.hpp"
#include "automation_protocol.hpp"
#include "automation_tracking_json.hpp"
#include "vecto/core/automation_tracking.hpp"
#include "vecto/core/automation_tracking_calibration.hpp"
#include "vecto/core/automation_tracking_solve.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <cstdlib>
#include <map>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

// API-028 (docs/slices/API-028-tracking.md): point-tracking runs as jobs. TrackingCommands::start launches the run
// over the explicit range; the desktop's tracking timer polls it and accepts the finished run (or the prefix a Stop
// keeps) as one `Accept Point Tracking` step unless its inputs changed. One run at a time; results are retained like
// physics jobs.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;
constexpr std::string_view kDiscarded = "Analysis discarded";
}  // namespace

struct TrackingJobs::Impl final {
  struct Job final {
    QString id;
    Uuid tracker;
    std::vector<Uuid> tracks;
    std::vector<const void*> samples;  // each run track's accepted samples when the run started
    std::int32_t first{}, last{};
    bool cancelled{};
    // API-045 Camera Track / Solve / Refine: accepted when the tracker's solve or frame table changes.
    bool camera{};
    QString action;
    const void* solve{};
    const void* frames{};
    // TRACK-005 Dense Point Cloud (a camera action): accepted when the desktop placed the written capture, a
    // Gaussian Splat the document did not have when the job started.
    bool dense{};
    std::unordered_set<Uuid> splats;
    // API-045 Lens Calibration: the dialog's scan and fit; Apply when it finishes calibrated.
    std::shared_ptr<TrackingCalibrationRun> calibration;
    bool lens{};
    mutable TrackingCalibrationSnapshot snapshot;
    QJsonObject result;
    qint64 finished{-1};
  };
  EditorServices& editor;
  std::function<void()> changed;
  QElapsedTimer clock;
  std::map<QString, std::shared_ptr<Job>> jobs;
  std::shared_ptr<Job> active;
  Impl(EditorServices& services, std::function<void()> callback) : editor(services), changed(std::move(callback)) {
    clock.start();
  }
  std::vector<const void*> samples_of(const Job& job) const {
    std::vector<const void*> result;
    const auto* tracker = editor.session.document().motion_tracking.find(job.tracker);
    for (const auto& track : job.tracks) {
      const auto* point = tracker ? tracker->points.find(track) : nullptr;
      result.push_back(point ? point->samples.get() : nullptr);
    }
    return result;
  }
  void purge() {
    std::erase_if(jobs, [&](const auto& entry) {
      return entry.second->finished >= 0 && clock.elapsed() - entry.second->finished >= kRetentionMs;
    });
    while (jobs.size() >= kRetained) {
      auto oldest = jobs.end();
      for (auto it = jobs.begin(); it != jobs.end(); ++it)
        if (it->second->finished >= 0 && (oldest == jobs.end() || it->second->finished < oldest->second->finished)) oldest = it;
      if (oldest == jobs.end()) break;
      jobs.erase(oldest);
    }
  }
  std::shared_ptr<Job> find(const QString& id) {
    purge();
    const auto found = jobs.find(id);
    if (found == jobs.end()) throw Error("result_unavailable", "Tracking job is unknown or its 600-second retention expired");
    return found->second;
  }
  [[nodiscard]] bool running(const Job& job) const {
    if (job.calibration) return !(job.snapshot = job.calibration->poll()).finished;
    const auto& progress = editor.tracking.progress();
    if (job.dense) return editor.tracking.dense_running() && progress.tracker == job.tracker;
    if (job.camera) return editor.tracking.camera_running() && progress.tracker == job.tracker;
    return progress.running && progress.tracker == job.tracker;
  }
  // The document's Gaussian Splat objects, in hierarchy order.
  [[nodiscard]] std::vector<Uuid> splats() const {
    std::vector<Uuid> result;
    const auto& document = editor.session.document();
    for (const auto& node : document.visible_order()) {
      const auto* image = document.raster.find_image(node);
      if (image && image->splat) result.push_back(node);
    }
    return result;
  }
  // The desktop's tracking timer read the written capture and placed it as the one "Dense Point Cloud" step, or
  // reported why nothing was placed (Stop, a failure, a solve or alignment that changed while the job ran).
  void finish_dense(Job& job) {
    const auto message = editor.tracking.progress().message;
    const std::string_view said(message);
    const bool stopped = job.cancelled || said.starts_with("Stopped");
    const bool discarded = said.starts_with("Dense Point Cloud discarded");
    const bool failed = said.starts_with("Dense Point Cloud failed");

    QJsonArray created;
    if (!stopped && !discarded && !failed) {
      for (const auto& splat : splats()) {
        if (!job.splats.contains(splat)) created.append(text(splat.text()));
      }
    }
    const bool committed = !created.isEmpty();

    QJsonObject result{{"committed", committed}, {"created", created}, {"message", text(message)},
        {"history", QJsonObject{{"recorded", committed},
                                {"label", committed ? QJsonValue("Dense Point Cloud") : QJsonValue()},
                                {"stack", "document_undo"}}}};
    if (stopped) {
      result["status"] = "cancelled";
    } else if (committed) {
      result["status"] = "completed";
    } else {
      result["status"] = "failed";
      result["code"] = discarded ? "stale_context" : "operation_failed";
    }
    job.result = result;
    job.finished = clock.elapsed();
    if (committed && changed) changed();
  }
  [[nodiscard]] std::pair<const void*, const void*> solve_of(const Uuid& tracker) const {
    const auto* intent = editor.session.document().motion_tracking.find(tracker);
    return intent ? std::pair<const void*, const void*>{intent->solve.get(), intent->frames.get()} : std::pair<const void*, const void*>{};
  }
  void finish_camera(Job& job) {
    const auto message = editor.tracking.progress().message;
    const auto [solve, frames] = solve_of(job.tracker);
    const bool committed = solve != job.solve || frames != job.frames;
    QJsonObject result{{"committed", committed}, {"message", text(message)},
        {"history", QJsonObject{{"recorded", committed},
                                {"label", committed ? QJsonValue(text(editor.session.undo_label())) : QJsonValue()},
                                {"stack", "document_undo"}}}};
    const std::string_view said(message);
    if (job.cancelled || said.starts_with("Stopped")) result["status"] = "cancelled";
    else if (!committed && said.starts_with("Camera solve discarded")) { result["status"] = "failed"; result["code"] = "stale_context"; }
    else if (!committed) { result["status"] = "failed"; result["code"] = "operation_failed"; }
    else result["status"] = "completed";
    job.result = result;
    job.finished = clock.elapsed();
    if (committed && changed) changed();
  }
  QJsonObject submit_camera(const QJsonObject& params) {
    const auto expected = state(object(params, "expected"), editor.automation.state());
    TrackingCameraRequest request;
    request.tracker = string(params, "tracker").toStdString();
    const auto action = params.contains("action") ? string(params, "action") : QStringLiteral("track");
    if (action == "solve") request.action = TrackingCameraAction::solve;
    else if (action == "refine") request.action = TrackingCameraAction::refine;
    else if (action == "dense_cloud") request.action = TrackingCameraAction::dense_cloud;
    else if (action != "track") throw Error("invalid_request", "action is track, solve, refine or dense_cloud");
    tick();
    const auto native = editor.automation.start_camera_solve(expected, request);
    if (native.refusal) return with_tracking_refusal(QJsonObject{{"state", state(native.state)}}, *native.refusal, native.refused);
    auto job = std::make_shared<Job>();
    job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job->tracker = native.tracker;
    job->camera = true;
    job->action = action;
    std::tie(job->solve, job->frames) = solve_of(native.tracker);
    job->dense = request.action == TrackingCameraAction::dense_cloud;
    if (job->dense) {
      const auto present = splats();
      job->splats.insert(present.begin(), present.end());
    }
    job->first = native.first;
    job->last = native.last;
    jobs.emplace(job->id, job);
    active = job;
    return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", "tracking_camera"},
            {"action", action}, {"tracker", text(native.tracker.text())},
            {"range", QJsonObject{{"first", native.first}, {"last", native.last}}}, {"message", text(native.message)},
            {"state", state(native.state)}};
  }
  void tick() {
    if (!active || running(*active)) return;
    const auto job = active;
    active.reset();
    if (job->dense) return finish_dense(*job);
    if (job->camera) return finish_camera(*job);
    if (job->calibration) {
      job->result = finish_tracking_calibration(editor, *job->calibration, job->snapshot, job->cancelled);
      job->finished = clock.elapsed();
      job->calibration.reset();
      if (job->result.value("committed").toBool() && changed) changed();
      return;
    }
    const auto message = editor.tracking.progress().message;
    const bool committed = samples_of(*job) != job->samples;
    QJsonArray tracks;
    for (const auto& track : job->tracks) tracks.append(text(track.text()));
    QJsonObject result{{"committed", committed}, {"tracks", tracks}, {"message", text(message)},
        {"history", QJsonObject{{"recorded", committed},
                                {"label", committed ? QJsonValue("Accept Point Tracking") : QJsonValue()},
                                {"stack", "document_undo"}}}};
    if (job->cancelled) result["status"] = "cancelled";
    else if (std::string_view(message).starts_with(kDiscarded) && !committed) {
      result["status"] = "failed";
      result["code"] = "stale_context";
    } else {
      result["status"] = "completed";
    }
    job->result = result;
    job->finished = clock.elapsed();
    if (committed && changed) changed();
  }
};

TrackingJobs::TrackingJobs(EditorServices& editor, std::function<void()> changed)
    : impl_(std::make_unique<Impl>(editor, std::move(changed))) {}
TrackingJobs::~TrackingJobs() = default;
void TrackingJobs::tick() { impl_->tick(); }
bool TrackingJobs::owns(const QString& id) { impl_->purge(); return impl_->jobs.contains(id); }

QJsonObject TrackingJobs::read(const QString& method, const QJsonObject& params) {
  if (method == "tracking_solve") return describe_tracking_solve(impl_->editor, params);
  return method == "tracking_samples" ? tracking_samples(impl_->editor, params) : describe_tracking(impl_->editor, params);
}

QJsonObject TrackingJobs::submit(const QString& method, const QJsonObject& params) {
  auto& self = *impl_;
  auto& editor = self.editor;
  if (method == "tracking_camera") return self.submit_camera(params);
  if (method == "tracking_calibrate") {
    self.tick();
    if (self.active) throw Error("busy", "A tracking job is running; wait for it or cancel it");
    auto job = std::make_shared<Impl::Job>();
    if (auto refused = submit_tracking_calibration(editor, params, job->calibration); !refused.isEmpty()) return refused;
    job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job->tracker = job->calibration->tracker;
    job->lens = true;
    self.jobs.emplace(job->id, job);
    self.active = job;
    return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", "tracking_calibrate"},
            {"tracker", text(job->tracker.text())}, {"state", state(editor.automation.state())}};
  }
  if (method != "tracking_track") return tracking_edit(params, editor);
  const auto expected = state(object(params, "expected"), editor.automation.state());
  TrackingRunRequest request;
  request.tracker = string(params, "tracker").toStdString();
  request.tracks = id_array(params, "tracks", false);
  request.first = frame_of(params, "first");
  request.last = frame_of(params, "last");
  self.tick();
  const auto native = editor.automation.start_tracking(expected, request);
  if (native.refusal) return with_tracking_refusal(QJsonObject{{"state", state(native.state)}}, *native.refusal, native.refused);
  auto job = std::make_shared<Impl::Job>();
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->tracker = native.tracker;
  for (const auto& track : editor.tracking.progress().tracks) job->tracks.push_back(track);
  job->samples = self.samples_of(*job);
  job->first = request.first;
  job->last = request.last;
  self.jobs.emplace(job->id, job);
  self.active = job;
  QJsonArray tracks;
  for (const auto& track : native.tracks) tracks.append(text(track));
  return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", "tracking_track"},
          {"tracker", text(native.tracker.text())}, {"tracks", tracks}, {"message", text(native.message)},
          {"state", state(native.state)}};
}

QJsonObject TrackingJobs::get(const QString& id) {
  auto& self = *impl_;
  self.tick();
  const auto job = self.find(id);
  QJsonObject result;
  if (job->finished >= 0) result = job->result;
  else result = {{"status", "running"}, {"message", text(self.editor.tracking.progress().message)}};
  result["state"] = state(self.editor.automation.state());
  result["job_id"] = id;
  result["job_kind"] = "tracking";
  result["kind"] = job->lens ? "tracking_calibrate"
                 : job->camera ? "tracking_camera" : "tracking_track";
  if (job->camera) result["action"] = job->action;
  result["tracker"] = text(job->tracker.text());
  result["range"] = QJsonObject{{"first", job->first}, {"last", job->last}};
  const auto done = job->finished >= 0 ? 0 : job->calibration ? job->snapshot.examined : self.editor.tracking.progress().completed;
  result["progress"] = QJsonObject{{"phase", job->finished >= 0 ? "finished" : job->calibration ? text(job->snapshot.phase)
                                            : job->dense ? QString("dense_cloud")
                                            : job->camera ? QString("camera") : QString("tracking")},
                                   {"done", static_cast<qint64>(done)},
                                   {"total", static_cast<qint64>(job->lens ? job->snapshot.total : std::abs(job->last - job->first) + 1)}};
  result["expires_in_seconds"] = job->finished < 0 ? QJsonValue::Null
      : QJsonValue(std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000));
  return result;
}

QJsonObject TrackingJobs::cancel(const QString& id) {
  auto& self = *impl_;
  self.tick();  // a run that already finished reports its own outcome
  const auto job = self.find(id);
  if (job->finished < 0) {
    job->cancelled = true;
    if (job->calibration) job->calibration->stop();  // the dialog's Stop: nothing is applied
    else if (self.running(*job)) self.editor.tracking.stop();  // the desktop's Stop: keeps the valid tracked prefix
  }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
