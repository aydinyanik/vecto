#include "automation_physics.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_physics.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/physics_bake.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <thread>

// API-027 (docs/slices/API-027-physics.md): physics bakes as jobs. The Bake / Re-bake dialog's preparation runs on a
// worker over an immutable document copy with its stop token and progress; the editor thread commits the prepared
// bake only at the planned state. One bake runs at a time; results are retained like editorial jobs.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;
constexpr int kReceiptRefusals = 48;

QJsonObject refusal(const AutomationState& current, const LifecycleRefusal& refused,
                    const std::vector<PropertyTargetRefusal>& targets = {}) {
  QJsonObject result{{"state", state(current)},
      {"error", QJsonObject{{"code", text(refused.code)}, {"message", text(refused.message)}}}};
  QJsonArray items;
  for (const auto& item : targets) {
    if (items.size() == kReceiptRefusals) break;
    items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = items;
  return result;
}
QJsonObject failed(const QString& code, const QString& message) {
  return {{"status", "failed"}, {"committed", false}, {"code", code}, {"message", message}};
}
std::int32_t frame(const QJsonObject& o, const QString& key) {
  const auto value = number(o, key);
  if (std::floor(value) != value || std::abs(value) > 1000000000) throw Error("invalid_request", "Frames are integers");
  return static_cast<std::int32_t>(value);
}
QJsonArray id_list(const std::vector<Uuid>& ids) {
  QJsonArray result;
  for (const auto& id : ids) result.append(text(id.text()));
  return result;
}
}  // namespace

struct PhysicsJobs::Impl final {
  struct Job final {
    QString id;
    AutomationState source;
    std::vector<Uuid> owners;
    std::int32_t first{}, last{};
    std::size_t keys{};
    std::stop_source stop;
    bool cancelled{};
    QJsonObject result;
    qint64 finished{-1};
    std::atomic<bool> done{};
    std::atomic<std::size_t> completed{}, total{};
    std::mutex mutex;
    std::optional<PhysicsBakeResult> prepared;
    std::jthread worker;  // last: joins before the members it writes are destroyed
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
      for (auto it = jobs.begin(); it != jobs.end(); ++it)
        if (it->second->finished >= 0 && (oldest == jobs.end() || it->second->finished < oldest->second->finished)) oldest = it;
      if (oldest == jobs.end()) break;
      jobs.erase(oldest);
    }
  }
  std::shared_ptr<Job> find(const QString& id) {
    purge();
    const auto found = jobs.find(id);
    if (found == jobs.end()) throw Error("result_unavailable", "Physics job is unknown or its 600-second retention expired");
    return found->second;
  }
  QJsonObject commit(Job& job) {
    std::optional<PhysicsBakeResult> prepared;
    { std::lock_guard lock(job.mutex); prepared = std::move(job.prepared); }
    if (!prepared) return failed("operation_failed", "Bake failed");
    const auto metrics = prepared->metrics;
    const auto native = editor.automation.commit_physics_bake(job.source, std::move(*prepared));
    if (native.refusal) return failed(text(native.refusal->code), text(native.refusal->message));
    return {{"status", "completed"}, {"committed", true}, {"owners", id_list(job.owners)},
            {"keys", static_cast<qint64>(job.keys)}, {"message", text(native.message)},
            {"metrics", QJsonObject{{"sampled_position_error", metrics.sampled_position_error},
                                    {"sampled_angle_error", metrics.sampled_angle_error},
                                    {"midpoint_position_error", metrics.midpoint_position_error},
                                    {"midpoint_angle_error", metrics.midpoint_angle_error},
                                    {"sampling_ms", metrics.sampling_ms}}},
            {"state", state(editor.automation.state())}, {"dirty", editor.session.dirty()},
            {"history", QJsonObject{{"recorded", native.history_recorded},
                                    {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()},
                                    {"stack", "document_undo"}}}};
  }
  void tick() {
    purge();
    if (!active || !active->done.load(std::memory_order_acquire)) return;
    const auto job = active;
    active.reset();
    job->worker.join();
    if (job->cancelled) job->result = {{"status", "cancelled"}, {"committed", false}};
    else {
      try { job->result = commit(*job); }
      catch (const std::exception& failure) { job->result = failed("operation_failed", QString::fromUtf8(failure.what())); }
    }
    { std::lock_guard lock(job->mutex); job->prepared.reset(); }
    job->finished = clock.elapsed();
    if (job->result.value("committed").toBool() && changed) changed();
  }
};

PhysicsJobs::PhysicsJobs(EditorServices& editor, std::function<void()> changed)
    : impl_(std::make_unique<Impl>(editor, std::move(changed))) {}
PhysicsJobs::~PhysicsJobs() {
  // Workers watch their job's own stop source, not the jthread's token: request it
  // before the members join, so teardown (Python & MCP off, quit) does not wait for
  // a running bake to finish.
  if (impl_->active) impl_->active->stop.request_stop();
  for (const auto& [id, job] : impl_->jobs) job->stop.request_stop();
}
void PhysicsJobs::tick() { impl_->tick(); }
bool PhysicsJobs::owns(const QString& id) { impl_->purge(); return impl_->jobs.contains(id); }

QJsonObject PhysicsJobs::submit(const QString& method, const QJsonObject& params) {
  auto& self = *impl_;
  auto& editor = self.editor;
  if (method != "physics_bake") return physics_mutation(method, params, editor);
  const auto expected = state(object(params, "expected"), editor.automation.state());
  PhysicsBakeRequest request;
  if (!params.value("targets").isArray()) throw Error("invalid_request", "targets is an array of IDs");
  const auto targets = params.value("targets").toArray();
  if (targets.size() > static_cast<qsizetype>(kPhysicsTargets)) throw Error("limit_exceeded", "Bake at most 64 targets");
  for (const auto& item : targets) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    request.targets.push_back(item.toString().toStdString());
  }
  request.first = frame(params, "first");
  request.last = frame(params, "last");
  if (params.contains("replace") && !params.value("replace").isNull()) {
    if (!params.value("replace").isBool()) throw Error("invalid_request", "replace is a Boolean");
    request.replace = params.value("replace").toBool();
  }
  self.tick();
  if (self.active) return refusal(editor.automation.state(), {"busy", "Another physics bake is running; wait for it or cancel it"});
  const auto plan = editor.automation.plan_physics_bake(expected, request);
  if (plan.refusal) return refusal(plan.state, *plan.refusal, plan.refused);
  (void)editor.timeline.set_playing(false);  // as the dialog does; stopped playback keeps the planned state
  auto job = std::make_shared<Impl::Job>();
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->source = editor.automation.state();
  job->owners = plan.owners;
  job->first = plan.first;
  job->last = plan.last;
  job->keys = plan.keys;
  auto* raw = job.get();
  const PhysicsBakeOptions options{plan.first, plan.last, plan.replace};
  job->worker = std::jthread([raw, options, selection = plan.selection, token = job->stop.get_token(),
                              source = std::make_shared<const Document>(editor.session.document())] {
    try {
      auto result = prepare_physics_bake(source, selection, options, token, [raw](std::size_t done, std::size_t total) {
        raw->completed.store(done, std::memory_order_relaxed);
        raw->total.store(total, std::memory_order_relaxed);
      });
      std::lock_guard lock(raw->mutex);
      raw->prepared = std::move(result);
    } catch (...) {
      // A failed preparation leaves no prepared bake; the commit reports it.
    }
    raw->done.store(true, std::memory_order_release);
  });
  self.jobs.emplace(job->id, job);
  self.active = job;
  return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", "physics_bake"},
          {"owners", id_list(plan.owners)}, {"keys", static_cast<qint64>(plan.keys)},
          {"replaced_keys", static_cast<qint64>(plan.replaced_keys)}, {"state", state(job->source)}};
}

QJsonObject PhysicsJobs::get(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  QJsonObject result;
  if (job->finished >= 0) result = job->result;
  else result = {{"status", "running"}, {"state", state(job->source)}};
  result["job_id"] = id;
  result["job_kind"] = "physics";
  result["kind"] = "physics_bake";
  result["range"] = QJsonObject{{"first", job->first}, {"last", job->last}};
  result["progress"] = QJsonObject{{"phase", job->finished >= 0 ? "finished" : "simulating"},
                                   {"done", static_cast<qint64>(job->completed.load(std::memory_order_relaxed))},
                                   {"total", static_cast<qint64>(job->total.load(std::memory_order_relaxed))}};
  result["expires_in_seconds"] = job->finished < 0 ? QJsonValue::Null
      : QJsonValue(std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000));
  return result;
}

QJsonObject PhysicsJobs::cancel(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  if (job->finished < 0) { job->cancelled = true; job->stop.request_stop(); }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
