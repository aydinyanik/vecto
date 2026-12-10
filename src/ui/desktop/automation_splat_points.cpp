#include "automation_splat_points.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_splat_points.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/splat_point_commands.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

// Point Cloud > Mesh (docs/features/gaussian-splats.md section 12): a Gaussian Splat's point
// selection, Delete Points and the Mesh job. SplatPointCommands::mesh starts the job; the desktop's
// own timer (src/ui/windows/splat_mesh_controller.cpp) advances it and places the written mesh as
// the one "Mesh Points" step. This file only watches for that step and reports the new object.
// One Mesh job at a time; results are retained like the other jobs.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {

constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;
constexpr int kReceiptRefusals = 48;  // receipts stay within the 16 KiB retention reservation

// The order of SplatPointsAction.
constexpr std::array kActions{"select", "clear", "delete", "mesh", "stop"};

bool present(const QJsonObject& params, const QString& key) {
  return params.contains(key) && !params.value(key).isNull();
}

SelectionGesture gesture_of(const QString& mode) {
  if (mode == "replace") return SelectionGesture::replace;
  if (mode == "add") return SelectionGesture::add;
  if (mode == "toggle") return SelectionGesture::toggle;
  throw Error("invalid_request", "mode is replace, add or toggle");
}

std::vector<std::uint32_t> point_indices(const QJsonValue& value) {
  if (!value.isArray()) throw Error("invalid_request", "points is an array of point indices");
  const auto items = value.toArray();
  if (items.size() > static_cast<qsizetype>(kSplatPointIndices)) {
    throw Error("limit_exceeded",
                "Name at most 1024 point indices per call; add more with mode add or select with a box");
  }

  std::vector<std::uint32_t> points;
  points.reserve(static_cast<std::size_t>(items.size()));
  for (const auto& item : items) {
    const auto index = item.toDouble(-1);
    if (!item.isDouble() || std::floor(index) != index || index < 0 || index > 4294967295.0) {
      throw Error("invalid_request", "A point index is a non-negative integer");
    }
    points.push_back(static_cast<std::uint32_t>(index));
  }
  return points;
}

std::array<double, 3> corner(const QJsonObject& box, const QString& key) {
  const auto value = box.value(key);
  if (!value.isArray() || value.toArray().size() != 3) {
    throw Error("invalid_request", "A box has minimum and maximum corners of [x, y, z]");
  }
  const auto items = value.toArray();
  std::array<double, 3> result{};
  for (std::size_t axis = 0; axis < 3; ++axis) {
    const auto item = items.at(static_cast<qsizetype>(axis));
    if (!item.isDouble() || !std::isfinite(item.toDouble())) {
      throw Error("invalid_request", "A box corner is three finite numbers");
    }
    result[axis] = item.toDouble();
  }
  return result;
}

SplatPointsRequest request_of(const QJsonObject& params) {
  const auto token = string(params, "action");
  const auto found = std::ranges::find_if(kActions, [&](const char* name) { return token == name; });
  if (found == kActions.end()) {
    throw Error("invalid_request", "action is status, select, clear, delete, mesh or stop");
  }

  SplatPointsRequest request;
  request.action = static_cast<SplatPointsAction>(found - kActions.begin());
  request.target = string(params, "target").toStdString();
  if (request.action == SplatPointsAction::mesh && present(params, "all")) {
    if (!params.value("all").isBool()) throw Error("invalid_request", "all is true or false");
    request.all = params.value("all").toBool();
  }
  if (request.action != SplatPointsAction::select) return request;

  if (present(params, "mode")) request.gesture = gesture_of(string(params, "mode"));
  const bool points = present(params, "points");
  const bool box = present(params, "box");
  if (points == box) throw Error("invalid_request", "select names either points or a box");
  if (points) {
    request.points = point_indices(params.value("points"));
  } else {
    const auto corners = object(params, "box");
    request.box = SplatPointBox{corner(corners, "minimum"), corner(corners, "maximum")};
  }
  return request;
}

QJsonObject with_refusal(QJsonObject result, const LifecycleRefusal& refusal,
                         const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal.code)}, {"message", text(refusal.message)}};
  QJsonArray items;
  for (const auto& item : targets) {
    if (items.size() == kReceiptRefusals) break;
    items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = items;
  result["refused_count"] = static_cast<int>(targets.size());
  return result;
}

}  // namespace

bool splat_points_method(const QString& method) { return method == "splat_points"; }

bool splat_points_read(const QString& method, const QJsonObject& params) {
  return splat_points_method(method) && params.value("action").toString() == "status";
}

struct SplatPointJobs::Impl final {
  struct Job final {
    QString id;
    Uuid target;
    // The glTF references the document had when the job started: the placed mesh is a new one.
    std::unordered_set<Uuid> meshes;
    bool cancelled{};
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

  void purge() {
    std::erase_if(jobs, [&](const auto& entry) {
      return entry.second->finished >= 0 && clock.elapsed() - entry.second->finished >= kRetentionMs;
    });
    while (jobs.size() >= kRetained) {
      auto oldest = jobs.end();
      for (auto it = jobs.begin(); it != jobs.end(); ++it) {
        const bool finished = it->second->finished >= 0;
        if (finished && (oldest == jobs.end() || it->second->finished < oldest->second->finished)) oldest = it;
      }
      if (oldest == jobs.end()) break;
      jobs.erase(oldest);
    }
  }

  std::shared_ptr<Job> find(const QString& id) {
    purge();
    const auto found = jobs.find(id);
    if (found == jobs.end()) {
      throw Error("result_unavailable", "Mesh job is unknown or its 600-second retention expired");
    }
    return found->second;
  }

  // Built, or written and waiting for the desktop to place it.
  [[nodiscard]] bool running(const Job& job) const {
    const auto& points = editor.splat_points;
    return points.meshing() && points.progress().owner == job.target;
  }

  // The document's glTF references, in hierarchy order.
  [[nodiscard]] std::vector<Uuid> meshes() const {
    std::vector<Uuid> result;
    const auto& document = editor.session.document();
    for (const auto& node : document.visible_order()) {
      const auto* image = document.raster.find_image(node);
      if (image && image->gltf) result.push_back(node);
    }
    return result;
  }

  // The desktop's timer placed the written mesh as the one "Mesh Points" step, or the job said why
  // nothing was placed (Stop, a failure, a Point Cloud that changed while the mesh was built).
  void finish(Job& job) {
    const auto& progress = editor.splat_points.progress();
    const auto message = progress.owner == job.target ? progress.message : std::string{};
    const std::string_view said(message);
    const bool stopped = said.starts_with("Stopped");
    const bool discarded = said.starts_with("Mesh discarded");
    const bool failed = said.starts_with("Mesh failed");

    QJsonArray created;
    if (!said.empty() && !stopped && !discarded && !failed) {
      for (const auto& mesh : meshes()) {
        if (!job.meshes.contains(mesh)) created.append(text(mesh.text()));
      }
    }
    const bool committed = !created.isEmpty();

    QJsonObject result{{"committed", committed}, {"created", created}, {"message", text(message)},
        {"history", QJsonObject{{"recorded", committed},
                                {"label", committed ? QJsonValue("Mesh Points") : QJsonValue()},
                                {"stack", "document_undo"}}}};
    if (committed) {
      result["status"] = "completed";
    } else if (stopped || (job.cancelled && !discarded && !failed)) {
      result["status"] = "cancelled";
    } else {
      result["status"] = "failed";
      result["code"] = discarded ? "stale_context" : "operation_failed";
    }
    job.result = result;
    job.finished = clock.elapsed();
    if (committed && changed) changed();
  }

  void tick() {
    if (!active || running(*active)) return;
    const auto job = active;
    active.reset();
    finish(*job);
  }

  QJsonObject start(const SplatPointsReceipt& native, QJsonObject result) {
    auto job = std::make_shared<Job>();
    job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job->target = native.target;
    const auto present_meshes = meshes();
    job->meshes.insert(present_meshes.begin(), present_meshes.end());
    jobs.emplace(job->id, job);
    active = job;
    result["job_id"] = job->id;
    result["kind"] = "splat_mesh";
    return result;
  }
};

SplatPointJobs::SplatPointJobs(EditorServices& editor, std::function<void()> changed)
    : impl_(std::make_unique<Impl>(editor, std::move(changed))) {}
SplatPointJobs::~SplatPointJobs() = default;
void SplatPointJobs::tick() { impl_->tick(); }
bool SplatPointJobs::owns(const QString& id) { impl_->purge(); return impl_->jobs.contains(id); }

QJsonObject SplatPointJobs::read(const QJsonObject& params) {
  auto& editor = impl_->editor;
  const auto native = editor.automation.splat_points_status(string(params, "target").toStdString());
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) return with_refusal(result, *native.refusal, {});
  result["target"] = text(native.target);
  result["selected"] = static_cast<qint64>(native.selected);
  result["running"] = native.running;
  result["message"] = text(native.message);
  result["fraction"] = native.fraction;
  return result;
}

QJsonObject SplatPointJobs::submit(const QJsonObject& params) {
  auto& self = *impl_;
  auto& editor = self.editor;
  const auto request = request_of(params);
  const auto action = request.action;
  // Stop works in any editing state, like the inspector's button: it names no `expected` state.
  const auto current = editor.automation.state();
  const auto expected = action == SplatPointsAction::stop ? current : state(object(params, "expected"), current);

  self.tick();  // a job that already ended records its own outcome first
  const auto native = editor.automation.edit_splat_points(expected, request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);

  result["action"] = string(params, "action");
  result["target"] = text(native.target.text());
  result["selected"] = static_cast<qint64>(native.selected);
  result["running"] = native.running;
  result["message"] = text(native.message);
  result["status"] = native.committed ? "committed" : "completed";
  result["committed"] = native.committed;
  if (action == SplatPointsAction::delete_selected) {
    result["history"] = QJsonObject{{"recorded", native.history_recorded},
        {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()},
        {"stack", "document_undo"}};
  }
  if (action == SplatPointsAction::stop && self.active && self.active->target == native.target) {
    self.active->cancelled = true;
  }
  if (action == SplatPointsAction::mesh) return self.start(native, std::move(result));
  return result;
}

QJsonObject SplatPointJobs::get(const QString& id) {
  auto& self = *impl_;
  self.tick();
  const auto job = self.find(id);
  const bool finished = job->finished >= 0;
  const auto& progress = self.editor.splat_points.progress();

  QJsonObject result;
  QJsonObject phase{{"phase", finished ? "finished" : "meshing"}};
  if (finished) {
    result = job->result;
  } else {
    result = {{"status", "running"}, {"message", text(progress.message)}};
    phase["fraction"] = progress.fraction;
  }
  result["state"] = state(self.editor.automation.state());
  result["job_id"] = id;
  result["job_kind"] = "splat_mesh";
  result["kind"] = "splat_mesh";
  result["target"] = text(job->target.text());
  result["progress"] = phase;
  result["expires_in_seconds"] = !finished ? QJsonValue::Null
      : QJsonValue(std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000));
  return result;
}

QJsonObject SplatPointJobs::cancel(const QString& id) {
  auto& self = *impl_;
  self.tick();  // a job that already ended reports its own outcome
  const auto job = self.find(id);
  if (job->finished < 0) {
    job->cancelled = true;
    if (self.running(*job)) self.editor.splat_points.stop_mesh();  // the inspector's Stop: nothing is placed
  }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
