#include "automation_layer_3d_export.hpp"

#include "automation_protocol.hpp"
#include "../windows/layer_3d_export_jobs.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/layer_3d_export.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>

#include <algorithm>
#include <filesystem>
#include <map>
#include <type_traits>
#include <variant>

namespace vecto_desktop::automation {
using namespace vecto;
using namespace vecto::core;
using ui::windows::Layer3DExportJobs;
namespace {
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;

// The named 3D Layer owner; throws for anything else.
Uuid layer_of(EditorServices& editor, const QJsonObject& params) {
  if (!editor.session.document_open()) throw Error("no_document", "Open a document first");
  const auto value = string(params, "layer", 128);
  const Uuid id{value.toStdString()};
  if (!editor.session.document().layers_3d.find(id))
    throw Error("invalid_target", ("Not a 3D Layer: " + value).toUtf8().constData());
  return id;
}
QJsonValue json(const Layer3DExportValue& value) {
  return std::visit([](const auto& stored) -> QJsonValue {
    using T = std::decay_t<decltype(stored)>;
    if constexpr (std::is_same_v<T, std::string>) return text(stored);
    else return stored;
  }, value);
}
QString status_name(const ui::windows::Layer3DExportStatus& status) {
  if (status.running) return "exporting";
  if (status.succeeded) return "exported";
  if (!status.message.isEmpty()) return status.message.contains("cancelled") ? "cancelled" : "failed";
  return "idle";
}
QJsonObject describe_layer(EditorServices& editor, const Uuid& layer) {
  const auto& document = editor.session.document();
  const auto& settings = document.layers_3d.find(layer)->export_settings;
  QJsonArray fields;
  for (const auto& field : layer_3d_export_fields()) {
    QJsonObject entry{{"id", text(field.id)}, {"label", text(field.label)}, {"section", text(field.section)}};
    if (const auto value = layer_3d_export_value(settings, field.id)) entry["value"] = json(*value);
    if (const auto choices = layer_3d_export_choices(field.id); !choices.empty()) {
      QJsonArray names;
      for (const auto choice : choices) names.append(text(choice));
      entry["choices"] = names;
    }
    fields.append(entry);
  }
  const auto status = Layer3DExportJobs::instance().status(layer);
  QJsonObject result{{"layer", text(layer.text())}, {"name", text(document.name_of(layer))}, {"settings", fields},
                     {"status", status_name(status)},
                     {"path", status.path.isEmpty() ? QJsonValue() : QJsonValue(status.path)},
                     {"message", status.message.isEmpty() || status.running ? QJsonValue() : QJsonValue(status.message)},
                     {"warnings", QJsonArray::fromStringList(status.warnings)}};
  if (status.running)
    result["progress"] = QJsonObject{{"done", qint64(status.done)}, {"total", qint64(status.total)}};
  return result;
}
}  // namespace

bool layer_3d_export_method(const QString& method) { return method == "layer_3d_export"; }

struct Layer3DExportAutomation::Impl final {
  struct Job final {
    QString id;
    Uuid layer;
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
        if (it->second->finished >= 0 && (oldest == jobs.end() || it->second->finished < oldest->second->finished))
          oldest = it;
      if (oldest == jobs.end()) break;
      jobs.erase(oldest);
    }
  }
  std::shared_ptr<Job> find(const QString& id) {
    purge();
    const auto found = jobs.find(id);
    if (found == jobs.end())
      throw Error("result_unavailable", "3D Layer export job is unknown or its 600-second retention expired");
    return found->second;
  }
  QJsonObject update(Job& job) {
    if (job.finished >= 0) return job.result;
    const auto status = Layer3DExportJobs::instance().status(job.layer);
    if (status.running)
      return {{"status", "running"}, {"progress", QJsonObject{{"phase", "exporting"}, {"done", qint64(status.done)},
                                                              {"total", qint64(status.total)}}}};
    job.result = {{"committed", false}, {"layer", text(job.layer.text())}, {"path", status.path},
                  {"warnings", QJsonArray::fromStringList(status.warnings)}};
    if (status.succeeded) job.result["status"] = "completed";
    else if (job.cancelled || status.message.contains("cancelled")) job.result["status"] = "cancelled";
    else {
      job.result["status"] = "failed";
      job.result["code"] = "operation_failed";
      job.result["message"] = status.message;
    }
    job.finished = clock.elapsed();
    return job.result;
  }
};

Layer3DExportAutomation::Layer3DExportAutomation(EditorServices& editor) : impl_(std::make_unique<Impl>(editor)) {}
Layer3DExportAutomation::~Layer3DExportAutomation() = default;
bool Layer3DExportAutomation::owns(const QString& id) {
  impl_->purge();
  return impl_->jobs.contains(id);
}
void Layer3DExportAutomation::tick() {
  impl_->purge();
  for (auto& [_, job] : impl_->jobs) (void)impl_->update(*job);
}

QJsonObject Layer3DExportAutomation::describe(const QJsonObject& params) {
  auto& editor = impl_->editor;
  const auto layer = layer_of(editor, params);
  return {{"state", state(editor.automation.state())}, {"layer", describe_layer(editor, layer)},
          {"alembic_export", ui::windows::layer_3d_export_available()}};
}

QJsonObject Layer3DExportAutomation::submit(const QJsonObject& params) {
  auto& self = *impl_;
  auto& editor = self.editor;
  const auto layer = layer_of(editor, params);
  const auto path = string(params, "path", 4096);
  if (!path.endsWith(".abc", Qt::CaseInsensitive)) throw Error("invalid_request", "path is an absolute .abc file path");
  const std::filesystem::path file(path.toStdU16String());
  if (!file.is_absolute()) throw Error("invalid_request", "path is an absolute .abc file path");
  if (Layer3DExportJobs::instance().status(layer).running) throw Error("busy", "The 3D Layer is already exporting");
  if (const auto error = Layer3DExportJobs::instance().start(editor, layer, file); !error.isEmpty())
    return {{"state", state(editor.automation.state())},
            {"error", QJsonObject{{"code", "operation_failed"}, {"message", error}}}};
  auto job = std::make_shared<Impl::Job>();
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->layer = layer;
  self.jobs.emplace(job->id, job);
  self.purge();
  return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", "layer_3d_export"},
          {"layer", text(layer.text())}, {"state", state(editor.automation.state())}};
}

QJsonObject Layer3DExportAutomation::get(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  auto result = self.update(*job);
  result["job_id"] = id;
  result["job_kind"] = "layer_3d_export";
  result["kind"] = "layer_3d_export";
  if (job->finished >= 0) {
    result["progress"] = QJsonObject{{"phase", "finished"}};
    result["expires_in_seconds"] = std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000);
  } else {
    result["expires_in_seconds"] = QJsonValue::Null;
  }
  return result;
}

QJsonObject Layer3DExportAutomation::cancel(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  if (job->finished < 0) {
    job->cancelled = true;
    Layer3DExportJobs::instance().cancel(job->layer);
  }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
