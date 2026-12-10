#include "automation_content_fill.hpp"
#include "automation_paint.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_paint.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <thread>

// API-037 (docs/slices/API-037-content-fill-rasterize.md): Content-Aware Fill as a job, as the canvas runs it
// (src/ui/windows/product_canvas_content_fill.cpp): one fill at a time, results retained like the other jobs.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;
constexpr int kReceiptRefusals = 48;
constexpr std::array kOutputs{"new_layer", "current_layer"};
constexpr std::array kColors{"none", "default", "high"};
constexpr std::array kRotations{"none", "low", "medium", "high", "full"};

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens, std::size_t fallback) {
  if (!o.contains(key) || o.value(key).isNull()) return fallback;
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown output, color or rotation token");
}
QJsonArray id_list(const std::vector<Uuid>& ids) {
  QJsonArray result;
  for (const auto& id : ids) result.append(text(id.text()));
  return result;
}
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
QJsonObject options_json(const ContentFillOptions& options) {
  return {{"output", kOutputs[static_cast<std::size_t>(options.output)]},
          {"sample_all_layers", options.sample_all_layers}, {"patch_size", options.patch_size},
          {"structure", options.structure}, {"color", kColors[static_cast<std::size_t>(options.color)]},
          {"rotation", kRotations[static_cast<std::size_t>(options.rotation)]}};
}
QJsonObject rect_json(const PixelRect& rect) {
  return {{"x", rect.x}, {"y", rect.y}, {"width", rect.width}, {"height", rect.height}};
}
}  // namespace

bool content_fill_method(const QString& method) { return method == "paint_content_fill"; }

struct ContentFillJobs::Impl final {
  struct Job final {
    QString id;
    AutomationState source;
    std::shared_ptr<const ContentFillPlan> plan;
    Uuid layer;
    ContentFillOptions options;
    std::stop_source stop;
    bool cancelled{};
    QJsonObject result;
    qint64 finished{-1};
    std::atomic<bool> done{};
    std::mutex mutex;
    std::optional<ContentFillTiles> filled;
    std::string error;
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
  // A running fill stops before its worker joins (the jthread members join after this body).
  ~Impl() {
    for (const auto& [id, job] : jobs) job->stop.request_stop();
  }
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;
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
    if (found == jobs.end()) throw Error("result_unavailable", "Content-Aware Fill job is unknown or its 600-second retention expired");
    return found->second;
  }
  void tick() {
    purge();
    if (!active || !active->done.load(std::memory_order_acquire)) return;
    const auto job = active;
    if (job->cancelled) job->result = {{"status", "cancelled"}, {"committed", false}};
    else if (!job->filled) job->result = failed("operation_failed", QString::fromStdString(job->error.empty() ? "Content-Aware Fill failed" : job->error));
    else {
      const auto native = editor.automation.commit_content_fill(*job->plan, std::move(*job->filled));
      // A finished fill waits for an edit in progress to end, as on the canvas.
      // The tiles are only consumed by an applied fill, so a busy refusal keeps them for the next tick.
      if (native.refusal && native.refusal->code == "busy") return;
      if (native.refusal) job->result = failed(text(native.refusal->code), text(native.refusal->message));
      else
        job->result = {{"status", "completed"}, {"committed", true}, {"layer", text(job->layer.text())},
                       {"created", id_list(native.created)}, {"message", text(native.message)},
                       {"state", state(native.state)}, {"dirty", editor.session.dirty()},
                       {"history", QJsonObject{{"recorded", native.history_recorded},
                                               {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()},
                                               {"stack", "document_undo"}}}};
    }
    active.reset();
    job->worker.join();
    job->plan.reset();
    job->filled.reset();
    job->finished = clock.elapsed();
    if (job->result.value("committed").toBool() && changed) changed();
  }
};

ContentFillJobs::ContentFillJobs(EditorServices& editor, std::function<void()> changed)
    : impl_(std::make_unique<Impl>(editor, std::move(changed))) {}
ContentFillJobs::~ContentFillJobs() = default;
void ContentFillJobs::tick() { impl_->tick(); }
bool ContentFillJobs::owns(const QString& id) { impl_->purge(); return impl_->jobs.contains(id); }

QJsonObject ContentFillJobs::submit(const QJsonObject& params) {
  auto& self = *impl_;
  auto& editor = self.editor;
  const auto expected = state(object(params, "expected"), editor.automation.state());
  ContentFillRequest request;
  request.layer = string(params, "layer").toStdString();
  auto& options = request.options;
  options.output = static_cast<ContentFillOutput>(token(params, "output", kOutputs, 0));
  if (params.contains("sample_all_layers") && !params.value("sample_all_layers").isNull()) {
    if (!params.value("sample_all_layers").isBool()) throw Error("invalid_request", "sample_all_layers is a Boolean");
    options.sample_all_layers = params.value("sample_all_layers").toBool();
  }
  if (params.contains("patch_size") && !params.value("patch_size").isNull()) {
    const auto size = number(params, "patch_size");
    if (std::floor(size) != size || std::abs(size) > 1000) throw Error("invalid_request", "patch_size is an integer");
    options.patch_size = static_cast<int>(size);
  }
  if (params.contains("structure") && !params.value("structure").isNull()) options.structure = number(params, "structure");
  options.color = static_cast<ContentFillColor>(token(params, "color", kColors, 1));
  options.rotation = static_cast<ContentFillRotation>(token(params, "rotation", kRotations, 0));
  self.tick();
  if (self.active)
    return refusal(editor.automation.state(), {"busy", "Another Content-Aware Fill is running; wait for it or cancel it"});
  const auto sampler = paint_sampler();
  auto plan = std::make_shared<ContentFillPlan>(editor.automation.plan_content_fill(expected, request, &sampler));
  if (plan->refusal) return refusal(plan->state, *plan->refusal, plan->refused);
  auto job = std::make_shared<Impl::Job>();
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->source = editor.automation.state();
  job->layer = plan->layer;
  job->options = plan->options;
  const auto window = plan->window;
  const auto bounds = plan->mask.bounds();
  job->plan = plan;
  auto* raw = job.get();
  job->worker = std::jthread([raw, plan = std::shared_ptr<const ContentFillPlan>(plan), token = job->stop.get_token()] {
    try {
      auto tiles = run_content_fill(*plan, token);
      std::lock_guard lock(raw->mutex);
      raw->filled = std::move(tiles);
    } catch (const std::exception& error) {
      std::lock_guard lock(raw->mutex);
      raw->error = std::string("Content-Aware Fill: ") + error.what();
    }
    raw->done.store(true, std::memory_order_release);
  });
  self.jobs.emplace(job->id, job);
  self.active = job;
  return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", "content_fill"},
          {"layer", text(plan->layer.text())}, {"options", options_json(plan->options)},
          {"selection_bounds", rect_json(bounds)}, {"window", rect_json(window)}, {"state", state(job->source)}};
}

QJsonObject ContentFillJobs::get(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  QJsonObject result;
  if (job->finished >= 0) result = job->result;
  else result = {{"status", "running"}, {"state", state(job->source)}};
  result["job_id"] = id;
  result["job_kind"] = "content_fill";
  result["kind"] = "content_fill";
  result["layer"] = text(job->layer.text());
  result["options"] = options_json(job->options);
  result["progress"] = QJsonObject{{"phase", job->finished >= 0 ? "finished" : "filling"}};
  result["expires_in_seconds"] = job->finished < 0 ? QJsonValue::Null
      : QJsonValue(std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000));
  return result;
}

QJsonObject ContentFillJobs::cancel(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  if (job->finished < 0) { job->cancelled = true; job->stop.request_stop(); }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
