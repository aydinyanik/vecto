#include "automation_preview.hpp"
#include "automation_protocol.hpp"
#include "../../application/preview_worker.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/application/output_memory.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QUuid>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <map>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace vecto_desktop::automation {
using namespace vecto;
struct PreviewJobs::Impl final {
  struct Job final {
    QString id;
    core::AutomationState source;
    application::OutputSnapshot capture;
    QJsonObject targets, result;
    // Flattened worker targets and, per requested owner, how many follow in order.
    std::vector<application::PreviewTarget> worker_targets;
    std::vector<std::pair<QString, std::size_t>> owners;
    QByteArray png;
    core::ResourceBudget::Lease png_memory;
    std::optional<std::size_t> worker_peak;
    std::atomic<bool> done{};
    qint64 finished{-1};
    void release_capture() {
      const auto retiring_memory = capture.memory;
      capture = {};
    }
  };
  core::EditorServices& editor;
  // Editor-side captures and retained PNGs. The worker process has its own hard cap.
  core::ResourceBudget memory{application::kPreviewWorkerMemoryLimit};
  QElapsedTimer clock;
  std::map<QString, std::shared_ptr<Job>> jobs;
  std::deque<std::shared_ptr<Job>> waiting;
  std::shared_ptr<Job> active;
  std::jthread worker;
  explicit Impl(core::EditorServices& services) : editor(services) { clock.start(); }
  ~Impl() { if (worker.joinable()) { worker.request_stop(); worker.join(); } }
  void harvest() {
    if (active && active->done.load(std::memory_order_acquire)) {
      worker.join();
      active->finished = clock.elapsed();
      active->release_capture(); // Retire pins before releasing their shared charge.
      active.reset();
    }
    std::erase_if(jobs, [&](const auto& entry) {
      return entry.second->finished >= 0 && clock.elapsed() - entry.second->finished >= 60000;
    });
    start();
  }
  void start() {
    if (active || waiting.empty()) return;
    active = waiting.front(); waiting.pop_front();
    try {
      worker = std::jthread([job = active, retained = memory](std::stop_token stop) {
      try {
        auto rendered = application::run_preview_worker(job->capture, job->worker_targets, stop);
        job->worker_peak = rendered.worker_peak_bytes;
        if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
        QJsonArray values;
        std::size_t next{};
        for (const auto& [owner, count] : job->owners) {
          QJsonObject properties;
          for (std::size_t i = 0; i < count; ++i, ++next) {
            const auto& sampled = rendered.values.at(next);
            if (!sampled.value) throw Error("ineligible_property", "Property is unavailable for this owner");
            properties[text(sampled.property)] = value(*sampled.value);
          }
          values.append(QJsonObject{{"owner", owner}, {"values", properties}});
        }
        job->png_memory = retained.reserve(rendered.png.size(), "retained preview PNG");
        job->png = QByteArray(reinterpret_cast<const char*>(rendered.png.data()), static_cast<qsizetype>(rendered.png.size()));
        job->result = {{"status", "completed"}, {"values", values}, {"quality", "final"},
            {"frame", static_cast<double>(job->capture.frame)}, {"width", static_cast<int>(job->capture.size.width)},
            {"height", static_cast<int>(job->capture.size.height)}, {"mime_type", "image/png"}};
      } catch (const core::ResourceLimit& error) {
        job->result = {{"status", "failed"}, {"code", "limit_exceeded"}, {"message", QString::fromUtf8(error.what())}};
      } catch (const Error& error) {
        job->result = {{"status", "failed"}, {"code", error.code}, {"message", QString::fromUtf8(error.what())}};
      } catch (const std::exception& error) {
        job->result = {{"status", stop.stop_requested() ? "cancelled" : "failed"}, {"message", QString::fromUtf8(error.what())}};
      }
      job->done.store(true, std::memory_order_release);
      });
    } catch (const std::exception& error) {
      active->result = {{"status", "failed"}, {"message", QString::fromUtf8(error.what())}};
      active->release_capture(); active->finished = clock.elapsed(); active.reset();
    }
  }
  std::shared_ptr<Job> find(const QString& id) {
    harvest();
    const auto found = jobs.find(id);
    if (found == jobs.end()) throw Error("result_unavailable", "Preview is unknown or its 60-second retention expired");
    return found->second;
  }
};
PreviewJobs::PreviewJobs(core::EditorServices& editor) : impl_(std::make_unique<Impl>(editor)) {}
PreviewJobs::~PreviewJobs() = default;
void PreviewJobs::tick() { impl_->harvest(); }
QJsonObject PreviewJobs::submit(const QJsonObject& params) {
  auto& self = *impl_;
  self.harvest();
  if (self.waiting.size() >= 1 || self.jobs.size() >= 4) throw Error("busy", "Preview queue or four-result retention is full");
  if (self.editor.automation.busy()) throw Error("busy", "Finish the active edit before capturing a preview");
  const auto expected = state(object(params, "expected"), self.editor.automation.state());
  if (self.editor.automation.state() != expected) throw Error("stale_context", "Preview context changed before capture");
  const auto frame = number(params, "frame"), maximum = number(params, "max_size");
  if (std::floor(frame) != frame || frame < -2147483648.0 || frame > 2147483647.0 ||
      std::floor(maximum) != maximum || maximum < 1 || maximum > application::kPreviewMaxEdge)
    throw Error("limit_exceeded", "Preview requires an integer frame and a 1..4096 pixel bounding size");
  (void)inspect(self.editor.session.document(), params); // Validate all requested values before capture.
  const auto* board = self.editor.session.document().find_artboard(expected.artboard);
  if (!board) throw Error("not_found", "Preview artboard no longer exists");
  application::RasterExportPreset preset;
  preset.scale = std::min(maximum / board->width, maximum / board->height);
  auto capture = application::capture_output(self.editor, expected.artboard, preset, self.memory);
  capture.frame = static_cast<std::int64_t>(frame);
  if (capture.size.width > application::kPreviewMaxEdge || capture.size.height > application::kPreviewMaxEdge)
    throw Error("limit_exceeded", "Resolved preview dimensions exceed 4096 pixels");
  try { application::validate_preview_transfer(capture); }
  catch (const std::exception& error) { throw Error("unsupported_content", error.what()); }
  auto job = std::make_shared<Impl::Job>();
  // Targets were validated against this document above; reuse its interned ids.
  const auto& primitives = self.editor.session.document().primitives();
  for (const auto& item : params.value("targets").toArray()) {
    const auto target = item.toObject();
    const auto owner = string(target, "owner");
    const auto found = std::ranges::find_if(primitives, [&](const auto& primitive) { return text(primitive.id.text()) == owner; });
    const auto properties = target.value("properties").toArray();
    for (const auto& property : properties) job->worker_targets.push_back({found->id, property.toString().toStdString()});
    job->owners.emplace_back(owner, static_cast<std::size_t>(properties.size()));
  }
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->source = expected; job->capture = std::move(capture); job->targets = params;
  self.jobs.emplace(job->id, job); self.waiting.push_back(job); self.start();
  return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"state", state(expected)}};
}
QJsonObject PreviewJobs::get(const QString& id, bool pixels, qint64 offset) {
  auto& self = *impl_;
  const auto job = self.find(id);
  QJsonObject result;
  if (job->finished >= 0) result = job->result;
  else result["status"] = job == self.active ? "running" : "queued";
  result["job_id"] = id;
  result["state"] = state(job->source);
  result["context_changed"] = self.editor.automation.state() != job->source;
  const auto usage = self.memory.usage();
  // Worker figures are the kernel's whole-process account; editor figures are tracked charges.
  result["memory_accounting"] = QJsonObject{{"scope", "isolated_worker"},
      {"worker_limit_bytes", static_cast<double>(application::kPreviewWorkerMemoryLimit)},
      {"worker_peak_bytes", job->finished >= 0 && job->worker_peak ? QJsonValue(static_cast<double>(*job->worker_peak)) : QJsonValue()},
      {"editor_scope", "tracked_capture_and_retained_results"},
      {"editor_limit_bytes", static_cast<double>(usage.limit)}, {"editor_used_bytes", static_cast<double>(usage.used)},
      {"editor_peak_bytes", static_cast<double>(usage.peak)}};
  result["expires_in_seconds"] = job->finished < 0 ? QJsonValue::Null : QJsonValue(std::max<qint64>(0, 60 - (self.clock.elapsed() - job->finished) / 1000));
  if (pixels) {
    if (result["status"] != "completed") throw Error("not_ready", "Preview PNG is not available");
    // Chunks keep each reply within the 4 MiB response cap, base64 included.
    constexpr qint64 chunk = 2 * 1024 * 1024;
    if (offset < 0 || offset > job->png.size()) throw Error("invalid_request", "PNG offset is outside the preview");
    result["png_size"] = static_cast<double>(job->png.size());
    result["png_offset"] = static_cast<double>(offset);
    result["png_base64"] = QString::fromLatin1(job->png.mid(offset, chunk).toBase64());
  }
  return result;
}
QJsonObject PreviewJobs::cancel(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  if (job == self.active) self.worker.request_stop();
  else if (job->finished < 0) {
    std::erase(self.waiting, job);
    job->release_capture(); job->finished = self.clock.elapsed(); job->result = {{"status", "cancelled"}};
  }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id, false, 0)}};
}
} // namespace vecto_desktop::automation
