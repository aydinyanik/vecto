#include "automation_fx_bake.hpp"
#include "automation_protocol.hpp"
#include "../windows/fx_bake_jobs.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/automation_effects.hpp"
#include "vecto/core/editor_services.hpp"
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <algorithm>
#include <array>
#include <map>

// API-036 (docs/slices/API-036-fx-baker.md): FX Baker status, bakes and Clear Bake through the inspector's own
// FxBakeJobs. Bakes write derived cache files only, so a job never commits a document change; its record follows
// FxBakeJobs' progress and stop message. Finished records are retained like physics jobs.
namespace vecto_desktop::automation {
using namespace vecto;
using namespace vecto::core;
using ui::windows::FxBakeJobs;
using ui::windows::FxBakeSummary;
namespace {
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;
constexpr qsizetype kRuns = 64;

QJsonObject refusal(const AutomationState& current, const LifecycleRefusal& refused,
                    const std::vector<PropertyTargetRefusal>& targets = {}) {
  QJsonArray items;
  for (const auto& item : targets) items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  return {{"state", state(current)}, {"refused", items},
          {"error", QJsonObject{{"code", text(refused.code)}, {"message", text(refused.message)}}}};
}
std::vector<EffectRef> refs(const QJsonObject& params) {
  if (!params.value("bakers").isArray()) throw Error("invalid_request", "bakers is an array of {style, effect}");
  const auto items = params.value("bakers").toArray();
  if (items.size() > static_cast<qsizetype>(kFxBakers)) throw Error("limit_exceeded", "Name at most 16 FX Bakers");
  std::vector<EffectRef> result;
  for (const auto& item : items) {
    if (!item.isObject()) throw Error("invalid_request", "An FX Baker reference is {style, effect}");
    const auto o = item.toObject();
    result.push_back({string(o, "style").toStdString(), string(o, "effect").toStdString()});
  }
  return result;
}
EffectSelection selection(const FxBakerTarget& baker) { return {baker.definition, baker.effect}; }
QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result;
  for (const auto& value : values) result.append(text(value.text()));
  return result;
}
// The inspector's state line (FxBakerEffectControls::refresh_status), as tokens.
QString status(const FxBakeSummary& s) {
  const auto frames = s.baked + s.stale + s.missing;
  if (s.running) return "baking";
  if (!frames || s.baked + s.stale == 0) return "not_baked";
  if (s.baked == frames) return "baked";
  if (s.baked == 0 && s.missing == 0) return "stale";
  return s.stale ? "partially_stale" : "partially_baked";
}
QString message_code(const QString& message) {
  if (message.startsWith("Bake cancelled")) return "cancelled";
  if (message.contains("quota full")) return "quota_full";
  if (message.contains("no cache location")) return "no_location";
  if (message.startsWith("Nothing to bake")) return "nothing_to_bake";
  return "operation_failed";
}
QJsonObject describe_baker(EditorServices& editor, const FxBakerTarget& baker) {
  auto& jobs = FxBakeJobs::instance();
  const auto picked = selection(baker);
  const auto summary = jobs.summary(editor, picked);
  const auto states = jobs.frame_states(editor, picked);
  QJsonArray runs;
  bool truncated{};
  constexpr std::array kStates{"missing", "baked", "stale"};
  for (std::size_t i = 0; i < states.size();) {
    auto end = i;
    while (end + 1 < states.size() && states[end + 1].second == states[i].second && states[end + 1].first == states[end].first + 1) ++end;
    if (runs.size() == kRuns) { truncated = true; break; }
    runs.append(QJsonObject{{"first", static_cast<qint64>(states[i].first)}, {"last", static_cast<qint64>(states[end].first)},
                            {"state", kStates[static_cast<std::size_t>(states[i].second)]}});
    i = end + 1;
  }
  const auto folder = jobs.folder(editor, picked);
  QJsonObject frames{{"baked", static_cast<qint64>(summary.baked)}, {"stale", static_cast<qint64>(summary.stale)},
                     {"missing", static_cast<qint64>(summary.missing)},
                     {"count", static_cast<qint64>(summary.baked + summary.stale + summary.missing)},
                     {"first", states.empty() ? QJsonValue() : QJsonValue(static_cast<qint64>(states.front().first))},
                     {"last", states.empty() ? QJsonValue() : QJsonValue(static_cast<qint64>(states.back().first))}};
  return {{"style", text(baker.ref.style)}, {"effect", text(baker.effect.text())},
          {"definition", text(baker.definition.text())}, {"owners", ids(baker.owners)}, {"enabled", baker.enabled},
          {"format", text(fx_baker_format_name(baker.settings.format))},
          {"range", text(fx_baker_range_name(baker.settings.range))}, {"auto_rebake", baker.settings.auto_rebake},
          {"status", status(summary)}, {"frames", frames}, {"runs", runs}, {"runs_truncated", truncated},
          {"disk_bytes", static_cast<qint64>(summary.disk_bytes)},
          {"folder", folder.isEmpty() ? QJsonValue() : QJsonValue(QDir::toNativeSeparators(folder))},
          {"progress", QJsonObject{{"running", summary.running}, {"done", static_cast<qint64>(summary.done)},
                                   {"total", static_cast<qint64>(summary.total)}}},
          {"message", summary.message.isEmpty() || summary.running ? QJsonValue() : QJsonValue(summary.message)}};
}
}  // namespace

bool fx_bake_method(const QString& method) { return method == "fx_bake" || method == "fx_bake_clear"; }

struct FxBakeAutomation::Impl final {
  struct Job final {
    QString id, mode;
    std::vector<FxBakerTarget> bakers;
    std::vector<std::size_t> queued;  // frames queued per Baker by FxBakeJobs::start
    bool cancelled{};
    qint64 finished{-1};
    QJsonObject result;
  };
  EditorServices& editor;
  QObject watch_lifetime;
  QElapsedTimer clock;
  std::map<QString, std::shared_ptr<Job>> jobs;
  explicit Impl(EditorServices& services) : editor(services) { clock.start(); }

  void purge() {
    std::erase_if(jobs, [&](const auto& entry) {
      return entry.second->finished >= 0 && clock.elapsed() - entry.second->finished >= kRetentionMs;
    });
    while (jobs.size() > kRetained) {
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
    if (found == jobs.end()) throw Error("result_unavailable", "FX bake job is unknown or its 600-second retention expired");
    return found->second;
  }
  // Running: progress over the Bakers this job queued; finished: the final record.
  QJsonObject update(Job& job) {
    if (job.finished >= 0) return job.result;
    std::size_t done{}, total{};
    bool running{};
    QString message;
    for (std::size_t i = 0; i < job.bakers.size(); ++i) {
      if (!job.queued[i]) continue;
      const auto summary = FxBakeJobs::instance().summary(editor, selection(job.bakers[i]));
      running = running || summary.running;
      done += summary.done;
      total += summary.running ? summary.total : job.queued[i];
      if (!summary.message.isEmpty()) message = summary.message;
    }
    if (running) {
      return {{"status", "running"}, {"progress", QJsonObject{{"phase", "baking"}, {"done", static_cast<qint64>(done)},
                                                              {"total", static_cast<qint64>(total)}}}};
    }
    QJsonArray bakers;
    for (const auto& baker : job.bakers) bakers.append(describe_baker(editor, baker));
    std::size_t queued{};
    for (const auto count : job.queued) queued += count;
    job.result = {{"committed", false}, {"frames", static_cast<qint64>(queued)}, {"bakers", bakers}};
    const auto code = message.isEmpty() ? QString() : message_code(message);
    if (job.cancelled || code == "cancelled") job.result["status"] = "cancelled";
    else if (!code.isEmpty()) {
      job.result["status"] = "failed";
      job.result["code"] = code;
      job.result["message"] = message;
    } else job.result["status"] = "completed";
    job.finished = clock.elapsed();
    return job.result;
  }
};

FxBakeAutomation::FxBakeAutomation(EditorServices& editor) : impl_(std::make_unique<Impl>(editor)) {}
FxBakeAutomation::~FxBakeAutomation() = default;
bool FxBakeAutomation::owns(const QString& id) { impl_->purge(); return impl_->jobs.contains(id); }
void FxBakeAutomation::tick() {
  impl_->purge();
  for (auto& [_, job] : impl_->jobs) (void)impl_->update(*job);
}

QJsonObject FxBakeAutomation::describe(const QJsonObject& params) {
  auto& editor = impl_->editor;
  const auto names = refs(params);
  const auto plan = editor.automation.plan_fx_bakes(nullptr, names, false);
  if (plan.refusal) return refusal(plan.state, *plan.refusal, plan.refused);
  QJsonArray bakers;
  for (const auto& baker : plan.bakers) bakers.append(describe_baker(editor, baker));
  return {{"state", state(plan.state)}, {"bakers", bakers}};
}

QJsonObject FxBakeAutomation::submit(const QString& method, const QJsonObject& params) {
  auto& self = *impl_;
  auto& editor = self.editor;
  const auto names = refs(params);
  const auto expected = state(object(params, "expected"), editor.automation.state());
  const bool bake = method == "fx_bake";
  auto mode = FxBakeJobs::Mode::bake;
  if (bake && params.contains("mode") && !params.value("mode").isNull()) {
    const auto token = string(params, "mode");
    if (token == "rebake_stale") mode = FxBakeJobs::Mode::rebake_stale;
    else if (token != "bake") throw Error("invalid_request", "mode is bake or rebake_stale");
  }
  const auto plan = editor.automation.plan_fx_bakes(&expected, names, bake);
  if (plan.refusal) return refusal(plan.state, *plan.refusal, plan.refused);
  auto& jobs = FxBakeJobs::instance();
  jobs.watch(editor, self.watch_lifetime);  // Auto Re-bake, as the inspector starts it once a Baker is shown
  if (!bake) {
    QJsonArray cleared;
    qint64 bytes{};
    for (const auto& baker : plan.bakers) {
      bytes += static_cast<qint64>(jobs.summary(editor, selection(baker)).disk_bytes);
      jobs.clear(editor, selection(baker));
      cleared.append(text(baker.effect.text()));
    }
    return {{"status", "completed"}, {"committed", false}, {"cleared", cleared}, {"disk_bytes", bytes},
            {"history", QJsonObject{{"recorded", false}, {"label", QJsonValue()}, {"stack", "document_undo"}}},
            {"state", state(editor.automation.state())}};
  }
  // A Baker already baking would be skipped by FxBakeJobs; refuse instead so the job covers every named Baker.
  std::vector<PropertyTargetRefusal> busy;
  for (const auto& baker : plan.bakers)
    if (jobs.summary(editor, selection(baker)).running) busy.push_back({baker.ref.effect, {}, "running"});
  if (!busy.empty()) return refusal(plan.state, {"busy", "An FX Baker is already baking; wait for it or cancel it"}, busy);
  auto job = std::make_shared<Impl::Job>();
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->mode = mode == FxBakeJobs::Mode::bake ? "bake" : "rebake_stale";
  job->bakers = plan.bakers;
  for (const auto& baker : plan.bakers) {
    std::size_t queued{};
    if (const auto error = jobs.start(editor, selection(baker), mode, &queued); !error.isEmpty()) {
      for (const auto& started : job->bakers) jobs.cancel(selection(started));
      return {{"state", state(editor.automation.state())},
              {"error", QJsonObject{{"code", "operation_failed"}, {"message", error}}}};
    }
    job->queued.push_back(queued);
  }
  std::size_t frames{};
  for (const auto count : job->queued) frames += count;
  self.jobs.emplace(job->id, job);
  self.purge();
  QJsonArray bakers;
  for (const auto& baker : plan.bakers) bakers.append(text(baker.effect.text()));
  return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", "fx_bake"},
          {"mode", job->mode}, {"bakers", bakers}, {"frames", static_cast<qint64>(frames)},
          {"state", state(editor.automation.state())}};
}

QJsonObject FxBakeAutomation::get(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  auto result = self.update(*job);
  result["job_id"] = id;
  result["job_kind"] = "fx_bake";
  result["kind"] = "fx_bake";
  result["mode"] = job->mode;
  if (job->finished >= 0) {
    result["progress"] = QJsonObject{{"phase", "finished"}};
    result["expires_in_seconds"] = std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000);
  } else {
    result["expires_in_seconds"] = QJsonValue::Null;
  }
  return result;
}

QJsonObject FxBakeAutomation::cancel(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  if (job->finished < 0) {
    job->cancelled = true;
    for (const auto& baker : job->bakers) FxBakeJobs::instance().cancel(selection(baker));
  }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
