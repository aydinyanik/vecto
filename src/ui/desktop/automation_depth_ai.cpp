#include "automation_depth_ai.hpp"
#include "automation_protocol.hpp"
#include "../windows/depth_ai_models.hpp"
#include "vecto/core/depth_ai_analysis.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

namespace vecto_desktop::automation {
using namespace vecto;
using namespace vecto::core;
namespace {
using ui::windows::DepthAiModel;

QJsonObject failure(const char* code, const QString& message) {
  return {{"error", QJsonObject{{"code", code}, {"message", message}}}};
}

std::optional<DepthAiModel> find_model(const QString& id) {
  for (auto& model : ui::windows::depth_ai_models().models) {
    if (model.id == id) return std::move(model);
  }
  return std::nullopt;
}

struct InstallJob final {
  ~InstallJob() { cancelled = true; }
  QString model;
  std::atomic_bool cancelled{}, finished{};
  bool published{};
  std::mutex mutex;
  QString phase;
  qint64 done{}, total{};
  std::optional<QString> error;
  std::jthread worker;  // Last: joins before the state above is destroyed.
};
} // namespace

bool depth_ai_method(const QString& method) {
  return method == "depth_model_install" || method == "depth_model_remove";
}

struct DepthAiAutomation::Impl final {
  explicit Impl(EditorServices& services) : editor(services) {}
  EditorServices& editor;
  std::map<QString, std::shared_ptr<InstallJob>> jobs;

  [[nodiscard]] QJsonObject record(const QString& id, InstallJob& job) {
    QJsonObject result{{"job_id", id}, {"job_kind", "depth_model_install"}, {"kind", "depth_model_install"}, {"model", job.model}};
    std::lock_guard lock(job.mutex);
    if (!job.finished) {
      result["status"] = "running";
      result["progress"] = QJsonObject{{"phase", job.phase}, {"done", job.done}, {"total", job.total}};
    } else if (job.cancelled) {
      result["status"] = "cancelled";
    } else if (job.error) {
      result["status"] = "failed";
      result["error"] = QJsonObject{{"code", "operation_failed"}, {"message", *job.error}};
    } else {
      result["status"] = "completed";
      result["committed"] = false;
    }
    return result;
  }
};

DepthAiAutomation::DepthAiAutomation(EditorServices& editor) : impl_(std::make_unique<Impl>(editor)) {}
DepthAiAutomation::~DepthAiAutomation() = default;

QJsonObject DepthAiAutomation::models() {
  const auto list = ui::windows::depth_ai_models();
  QJsonArray entries;
  for (const auto& model : list.models) {
    entries.append(QJsonObject{{"id", model.id}, {"name", model.name}, {"license", model.license},
                               {"license_url", model.license_url}, {"source_url", model.source_url},
                               {"download_bytes", qint64(model.download_bytes())},
                               {"installed", ui::windows::depth_ai_model_is_installed(model.id)},
                               {"from_user_list", model.from_user_list},
                               // Only "depth_field" models can be a Depth (AI) Field's Model.
                               {"use", ui::windows::depth_ai_model_is_camera_tracking(model) ? "camera_tracking" : "depth_field"}});
  }
  return {{"models", entries}, {"problem", list.problem}, {"runtime_installed", ui::windows::depth_ai_runtime_is_installed()},
          {"runtime_download_bytes", qint64(ui::windows::depth_ai_runtime_download_bytes())}};
}

QJsonObject DepthAiAutomation::status(const QJsonObject& params) {
  auto& editor = impl_->editor;
  const auto& document = editor.session.document();
  QJsonArray results;
  for (const auto& value : params.value("targets").toArray()) {
    const auto target = value.toString();
    QJsonObject entry{{"target", target}};
    const auto wanted = target.toStdString();
    const auto& fields = document.fields();
    const auto field = is_uuid_v7(wanted)
        ? std::ranges::find_if(fields, [&](const auto& candidate) { return candidate.id.text() == wanted; })
        : fields.end();
    if (field == fields.end() || field->kind != FieldKind::depth_ai) {
      entry["state"] = "not_a_depth_field";
      results.append(entry);
      continue;
    }
    entry["model"] = QString::fromStdString(field->depth_ai_model);
    entry["model_installed"] = depth_ai_model_installed(field->depth_ai_model);
    const auto* image = field->image_reference ? document.raster.find_image(*field->image_reference) : nullptr;
    if (!image) {
      entry["state"] = "no_source";
    } else if (!entry["model_installed"].toBool()) {
      entry["state"] = "model_not_installed";
    } else {
      // Reading the status starts the analysis, like showing the Field's inspector.
      const auto key = depth_ai_analysis_key(*image, field->depth_ai_model);
      const auto analysis = image->video ? request_depth_ai_analysis(image->video_source, key)
                                         : request_depth_ai_analysis(editor.frame.image_pixels(*image), key);
      if (!analysis) {
        entry["state"] = "waiting_for_source";
      } else {
        const auto status = analysis->status();
        entry["state"] = !status.error.empty() ? "failed" : status.complete ? "complete" : "analyzing";
        entry["analyzed"] = qint64(status.analyzed);
        entry["total"] = qint64(status.total);
        entry["device"] = QString::fromStdString(status.device);
        entry["waiting"] = QString::fromStdString(status.waiting);
        entry["stored_bytes"] = qint64(analysis->stored_bytes());
        if (!status.error.empty()) entry["message"] = QString::fromStdString(status.error);
      }
    }
    results.append(entry);
  }
  return {{"fields", results}};
}

QJsonObject DepthAiAutomation::submit(const QString& method, const QJsonObject& params) {
  const auto id = params.value("model").toString();
  const auto model = find_model(id);
  if (method == "depth_model_remove") {
    if (!ui::windows::depth_ai_model_is_installed(id)) return failure("invalid_target", QStringLiteral("That model is not installed"));
    try {
      ui::windows::remove_depth_ai_model(id);
    } catch (const std::exception& error) {
      return failure("operation_failed", QString::fromUtf8(error.what()));
    }
    return {{"status", "completed"}, {"committed", false}, {"model", id}, {"removed", true}};
  }
  if (!model) return failure("invalid_target", QStringLiteral("No model with that id is listed"));
  if (ui::windows::depth_ai_model_is_installed(id)) {
    return {{"status", "completed"}, {"committed", false}, {"model", id}, {"already_installed", true}};
  }
  for (const auto& [existing, job] : impl_->jobs) {
    if (!job->finished) return failure("busy", QStringLiteral("A model is already installing; wait for it or cancel it"));
  }
  auto job = std::make_shared<InstallJob>();
  job->model = id;
  const auto job_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->worker = std::jthread([raw = job.get(), selected = *model](std::stop_token stop) {
    try {
      ui::windows::install_depth_ai_model(selected, raw->cancelled, stop, [raw](QString phase, auto done, auto total) {
        std::lock_guard lock(raw->mutex);
        raw->phase = std::move(phase);
        raw->done = qint64(done);
        raw->total = total ? qint64(*total) : 0;
      });
    } catch (const std::exception& error) {
      std::lock_guard lock(raw->mutex);
      raw->error = QString::fromUtf8(error.what());
    }
    raw->finished = true;
  });
  impl_->jobs.emplace(job_id, job);
  return {{"status", "completed"}, {"committed", false}, {"job_id", job_id}, {"kind", "depth_model_install"}, {"model", id}};
}

bool DepthAiAutomation::owns(const QString& id) {
  return impl_->jobs.contains(id);
}

QJsonObject DepthAiAutomation::get(const QString& id) {
  return impl_->record(id, *impl_->jobs.at(id));
}

QJsonObject DepthAiAutomation::cancel(const QString& id) {
  auto& job = *impl_->jobs.at(id);
  if (!job.finished) {
    job.cancelled = true;
    job.worker.request_stop();
  }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}

void DepthAiAutomation::tick() {
  for (auto& [id, job] : impl_->jobs) {
    if (!job->finished || job->published) continue;
    job->published = true;
    if (!job->error) ui::windows::configure_depth_ai_from_storage();
  }
}
} // namespace vecto_desktop::automation
