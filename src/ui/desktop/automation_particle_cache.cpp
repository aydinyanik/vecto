#include "automation_particle_cache.hpp"
#include "automation_protocol.hpp"
#include "../windows/particle_cache_jobs.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <algorithm>
#include <map>
#include <vector>

namespace vecto_desktop::automation {
using namespace vecto;
using namespace vecto::core;
using ui::windows::ParticleCacheJobs;
namespace {
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;
constexpr qsizetype kSystems = 64;

// The named 3D Particle Systems; throws for anything else.
std::vector<Uuid> systems(EditorServices& editor, const QJsonObject& params) {
  if (!editor.session.document_open()) throw Error("no_document", "Open a document first");
  if (!params.value("systems").isArray()) throw Error("invalid_request", "systems is an array of 3D Particle System IDs");
  const auto items = params.value("systems").toArray();
  if (items.isEmpty() || items.size() > kSystems) throw Error("limit_exceeded", "Name 1 to 64 3D Particle Systems");
  std::vector<Uuid> result;
  const auto& document = editor.session.document();
  for (const auto& item : items) {
    const Uuid id{item.toString().toStdString()};
    const auto* group = document.find_group(id);
    if (!group || !group->particles_3d || group->particles_3d->role != Particle3DRole::system)
      throw Error("invalid_target", ("Not a 3D Particle System: " + item.toString()).toUtf8().constData());
    if (std::ranges::find(result, id) == result.end()) result.push_back(id);
  }
  return result;
}
QString status(const ui::windows::ParticleCacheSummary& summary) {
  if (summary.running) return summary.exporting ? "exporting" : "baking";
  return summary.baked ? "baked" : "not_baked";
}
QJsonObject describe_system(EditorServices& editor, const Uuid& system) {
  const auto summary = ParticleCacheJobs::instance().summary(editor, system);
  const auto* group = editor.session.document().find_group(system);
  QJsonObject result{{"system", text(system.text())}, {"status", status(summary)},
                     {"use_cache", group && group->particles_3d && group->particles_3d->cache},
                     {"path", summary.path.isEmpty() ? QJsonValue() : QJsonValue(summary.path)},
                     {"message", summary.message.isEmpty() || summary.running ? QJsonValue() : QJsonValue(summary.message)}};
  if (summary.baked) {
    result["frames"] = static_cast<qint64>(summary.frames);
    result["first_frame"] = static_cast<qint64>(summary.first);
    result["last_frame"] = static_cast<qint64>(summary.last);
    result["disk_bytes"] = static_cast<qint64>(summary.bytes);
    result["max_particles"] = static_cast<qint64>(summary.slot_count);
  }
  if (summary.running)
    result["progress"] = QJsonObject{{"done", static_cast<qint64>(summary.done)}, {"total", static_cast<qint64>(summary.total)}};
  return result;
}
QString message_code(const QString& message) {
  if (message.contains("cancelled")) return "cancelled";
  if (message.startsWith("No cache location")) return "no_location";
  return "operation_failed";
}
}  // namespace

bool particle_cache_method(const QString& method) {
  return method == "particle_cache_bake" || method == "particle_cache_export" || method == "particle_cache_clear";
}

struct ParticleCacheAutomation::Impl final {
  struct Job final {
    QString id, kind;
    std::vector<Uuid> systems;
    bool cancelled{};
    qint64 finished{-1};
    QJsonObject result;
  };
  EditorServices& editor;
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
    if (found == jobs.end()) throw Error("result_unavailable", "Particle cache job is unknown or its 600-second retention expired");
    return found->second;
  }
  QJsonObject update(Job& job) {
    if (job.finished >= 0) return job.result;
    std::size_t done{}, total{};
    bool running{};
    QString message;
    for (const auto& system : job.systems) {
      const auto summary = ParticleCacheJobs::instance().summary(editor, system);
      running = running || summary.running;
      done += summary.done;
      total += summary.total;
      if (!summary.message.isEmpty()) message = summary.message;
    }
    if (running) {
      return {{"status", "running"}, {"progress", QJsonObject{{"phase", job.kind == "particle_cache_export" ? "exporting" : "baking"},
                                                              {"done", static_cast<qint64>(done)}, {"total", static_cast<qint64>(total)}}}};
    }
    QJsonArray described;
    if (editor.session.document_open())
      for (const auto& system : job.systems)
        if (editor.session.document().find_group(system)) described.append(describe_system(editor, system));
    job.result = {{"committed", false}, {"systems", described}};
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

ParticleCacheAutomation::ParticleCacheAutomation(EditorServices& editor) : impl_(std::make_unique<Impl>(editor)) {}
ParticleCacheAutomation::~ParticleCacheAutomation() = default;
bool ParticleCacheAutomation::owns(const QString& id) { impl_->purge(); return impl_->jobs.contains(id); }
void ParticleCacheAutomation::tick() {
  impl_->purge();
  for (auto& [_, job] : impl_->jobs) (void)impl_->update(*job);
}

QJsonObject ParticleCacheAutomation::describe(const QJsonObject& params) {
  auto& editor = impl_->editor;
  QJsonArray described;
  for (const auto& system : systems(editor, params)) described.append(describe_system(editor, system));
  return {{"state", state(editor.automation.state())}, {"systems", described},
          {"alembic_export", ui::windows::particle_points_export_available()}};
}

QJsonObject ParticleCacheAutomation::submit(const QString& method, const QJsonObject& params) {
  auto& self = *impl_;
  auto& editor = self.editor;
  auto& jobs = ParticleCacheJobs::instance();
  const auto named = systems(editor, params);
  if (method == "particle_cache_clear") {
    QJsonArray cleared;
    for (const auto& system : named) {
      if (const auto error = jobs.clear(editor, system); !error.isEmpty()) throw Error("operation_failed", error.toUtf8().constData());
      cleared.append(text(system.text()));
    }
    return {{"status", "completed"}, {"committed", false}, {"cleared", cleared},
            {"history", QJsonObject{{"recorded", false}, {"label", QJsonValue()}, {"stack", "document_undo"}}},
            {"state", state(editor.automation.state())}};
  }
  for (const auto& system : named)
    if (jobs.summary(editor, system).running) throw Error("busy", "A named 3D Particle System is already baking or exporting");
  std::vector<std::filesystem::path> files;
  if (method == "particle_cache_export") {
    if (named.size() != 1) throw Error("invalid_request", "Export one 3D Particle System per job");
    const auto path = string(params, "path", 4096);
    if (!path.endsWith(".abc", Qt::CaseInsensitive)) throw Error("invalid_request", "path is an absolute .abc file path");
    const std::filesystem::path file(path.toStdU16String());
    if (!file.is_absolute()) throw Error("invalid_request", "path is an absolute .abc file path");
    files.push_back(file);
  }
  auto job = std::make_shared<Impl::Job>();
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->kind = method;
  job->systems = named;
  for (std::size_t i = 0; i < named.size(); ++i) {
    const auto error = files.empty() ? jobs.bake(editor, named[i]) : jobs.export_alembic(editor, named[i], files[i]);
    if (!error.isEmpty()) {
      for (std::size_t started = 0; started < i; ++started) jobs.cancel(named[started]);
      return {{"state", state(editor.automation.state())},
              {"error", QJsonObject{{"code", message_code(error)}, {"message", error}}}};
    }
  }
  self.jobs.emplace(job->id, job);
  self.purge();
  QJsonArray ids;
  for (const auto& system : named) ids.append(text(system.text()));
  return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", method}, {"systems", ids},
          {"state", state(editor.automation.state())}};
}

QJsonObject ParticleCacheAutomation::get(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  auto result = self.update(*job);
  result["job_id"] = id;
  result["job_kind"] = job->kind;
  result["kind"] = job->kind;
  if (job->finished >= 0) {
    result["progress"] = QJsonObject{{"phase", "finished"}};
    result["expires_in_seconds"] = std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000);
  } else {
    result["expires_in_seconds"] = QJsonValue::Null;
  }
  return result;
}

QJsonObject ParticleCacheAutomation::cancel(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  if (job->finished < 0) {
    job->cancelled = true;
    for (const auto& system : job->systems) ParticleCacheJobs::instance().cancel(system);
  }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
