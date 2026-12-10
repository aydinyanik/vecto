#include "automation_editorial.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_editorial.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/editorial_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#ifdef VECTO_OTIO_EDITORIAL
#include "../windows/editorial_dialog.hpp"
#include "vecto/otio/editorial.hpp"
#endif
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <map>
#include <thread>

// API-024 (docs/slices/API-024-editorial.md): editorial describe, the native editorial edits and OTIO jobs.
namespace vecto_desktop::automation {
using namespace vecto;
using namespace vecto::core;
namespace {
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;
constexpr int kReceiptRefusals = 48, kReportLines = 64;
constexpr std::array kKinds{"marker_set", "marker_delete", "clip_timing", "retime_mode", "audio_output", "exposure_sheet"};

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
// Strings that may be empty (a marker name or colour is cleared with "").
std::string bounded(const QJsonObject& o, const QString& key, qsizetype maximum) {
  const auto v = o.value(key);
  if (!v.isString() || v.toString().toUtf8().size() > maximum) throw Error("invalid_request", "Expected a bounded string");
  return v.toString().toStdString();
}
std::int32_t frame(const QJsonObject& o, const QString& key) {
  const auto value = number(o, key);
  if (std::floor(value) != value || std::abs(value) > 1000000) throw Error("invalid_request", "Frames are integers within ±1000000");
  return static_cast<std::int32_t>(value);
}
std::filesystem::path path_of(const QJsonObject& o) {
  const auto value = o.value("path");
  if (!value.isString() || value.toString().isEmpty() || value.toString().toUtf8().size() > 4096)
    throw Error("invalid_request", "Paths are nonempty strings of at most 4096 bytes");
  return std::filesystem::path(value.toString().toStdU16String());
}
std::vector<std::string> ids(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many IDs");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
QJsonObject refusal(const AutomationState& current, const LifecycleRefusal& refused,
                    const std::vector<PropertyTargetRefusal>& targets = {}) {
  QJsonObject result{{"state", state(current)},
      {"error", QJsonObject{{"code", text(refused.code)}, {"message", text(refused.message)}}}};
  if (!targets.empty()) {
    QJsonArray items;
    for (const auto& item : targets) {
      if (items.size() == kReceiptRefusals) break;
      items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
    }
    result["refused"] = items;
    result["refused_count"] = static_cast<int>(targets.size());
  }
  return result;
}
[[maybe_unused]] QJsonObject failed(const QString& code, const QString& message) {
  return {{"status", "failed"}, {"committed", false}, {"code", code}, {"message", message}};
}
QJsonObject history(bool recorded, const std::string& label) {
  return {{"recorded", recorded}, {"label", recorded ? QJsonValue(text(label)) : QJsonValue()}, {"stack", "document_undo"}};
}
QJsonArray markers(const std::vector<EditorialMarkerView>& items) {
  QJsonArray result;
  for (const auto& m : items)
    result.append(QJsonObject{{"id", text(m.id)}, {"name", text(m.name)}, {"color", text(m.color)}, {"frame", m.frame},
        {"duration", m.duration}, {"start_seconds", m.start_seconds}, {"duration_seconds", m.duration_seconds}});
  return result;
}
[[maybe_unused]] QJsonArray lines(const std::vector<std::string>& report) {
  QJsonArray result;
  for (const auto& line : report) { if (result.size() == kReportLines) break; result.append(text(line)); }
  return result;
}
const ArtboardIntent* board_of(const Document& document, const QJsonObject& params, const Uuid& active) {
  if (!present(params, "artboard")) return document.find_artboard(active);
  const auto id = string(params, "artboard").toStdString();
  const auto& boards = document.artboards();
  const auto found = std::ranges::find_if(boards, [&](const ArtboardIntent& b) { return b.id.text() == id; });
  return found == boards.end() ? nullptr : &*found;
}

QJsonObject editorial_edit(const QJsonObject& params, EditorServices& editor) {
  EditorialEditRequest request;
  const auto kind = string(params, "kind");
  const auto token = std::ranges::find(kKinds, kind.toStdString());
  if (token == kKinds.end()) throw Error("invalid_request", "Unknown editorial edit kind");
  request.kind = static_cast<EditorialEditKind>(token - kKinds.begin());
  if (present(params, "artboard")) request.artboard = string(params, "artboard").toStdString();
  if (present(params, "marker")) request.marker = string(params, "marker").toStdString();
  if (present(params, "frame")) request.frame = frame(params, "frame");
  if (present(params, "duration")) request.duration = frame(params, "duration");
  if (present(params, "name")) request.name = bounded(params, "name", 32768);
  if (present(params, "color")) request.color = bounded(params, "color", 128);
  if (request.kind == EditorialEditKind::clip_timing) {
    if (!params.value("edits").isArray()) throw Error("invalid_request", "edits lists {clip, start?, in?, out?}");
    const auto edits = params.value("edits").toArray();
    if (edits.isEmpty() || edits.size() > static_cast<qsizetype>(kEditorialClipEdits))
      throw Error("limit_exceeded", "Name 1 to 64 clip edits");
    for (const auto& item : edits) {
      if (!item.isObject()) throw Error("invalid_request", "A clip edit is an object");
      const auto edit = item.toObject();
      EditorialClipTimingSpec spec{string(edit, "clip").toStdString(), {}, {}, {}};
      if (present(edit, "start")) spec.start = number(edit, "start");
      if (present(edit, "in")) spec.source_in = number(edit, "in");
      if (present(edit, "out")) spec.source_out = number(edit, "out");
      request.timing.push_back(std::move(spec));
    }
  }
  if (request.kind == EditorialEditKind::retime_mode) {
    request.clips = ids(params, "clips", kEditorialClipEdits);
    const auto mode = string(params, "mode");
    if (mode != "speed" && mode != "remap") throw Error("invalid_request", "mode is speed or remap");
    request.mode = mode == "speed" ? VideoRetimeMode::speed : VideoRetimeMode::remap;
  }
  if (present(params, "limiter")) {
    if (!params.value("limiter").isBool()) throw Error("invalid_request", "limiter is a Boolean");
    request.limiter = params.value("limiter").toBool();
  }
  if (present(params, "ceiling")) request.ceiling = number(params, "ceiling");
  if (request.kind == EditorialEditKind::exposure_sheet) request.path = path_of(params);
  if (present(params, "overwrite")) {
    if (!params.value("overwrite").isBool()) throw Error("invalid_request", "overwrite is a Boolean");
    request.overwrite = params.value("overwrite").toBool();
  }
  const auto native = editor.automation.edit_editorial(state(object(params, "expected"), editor.automation.state()), request);
  if (native.refusal) return refusal(native.state, *native.refusal, native.refused);
  QJsonObject result{{"status", native.history_recorded || request.kind == EditorialEditKind::exposure_sheet ? "committed" : "unchanged"},
      {"committed", native.committed}, {"kind", kind}, {"state", state(native.state)}, {"dirty", editor.session.dirty()},
      {"history", history(native.history_recorded, native.label)}};
  if (!native.marker.empty()) result["marker"] = text(native.marker);
  if (request.kind == EditorialEditKind::exposure_sheet)
    result["file"] = QJsonObject{{"path", QString::fromStdU16String(request.path.u16string())},
        {"bytes", static_cast<qint64>(native.bytes)}, {"columns", static_cast<qint64>(native.columns)},
        {"frames", static_cast<qint64>(native.frames)}};
  return result;
}
}  // namespace

bool editorial_method(const QString& method) {
  return method == "editorial_edit" || method == "editorial_import" || method == "editorial_export";
}

QJsonObject describe_editorial(EditorServices& editor, const QJsonObject& params) {
  const auto boards = present(params, "artboards") ? ids(params, "artboards", kEditorialArtboards) : std::vector<std::string>{};
  const auto native = editor.automation.describe_editorial(boards);
  if (native.refusal) return refusal(native.state, *native.refusal, native.refused);
  QJsonArray artboards;
  for (const auto& b : native.artboards) {
    QJsonArray clips;
    for (const auto& c : b.clips) {
      QJsonObject clip{{"id", text(c.id)}, {"name", text(c.name)}, {"kind", c.audio ? "audio" : "video"},
          {"start", c.start}, {"in", c.source_in}, {"out", c.source_out}, {"end", c.end},
          {"source_duration", c.source_duration}, {"fps", c.fps},
          {"retime", QJsonObject{{"mode", c.mode == VideoRetimeMode::remap ? "remap" : "speed"}, {"speed", c.speed}}},
          {"has_audio", c.has_audio}, {"locked", c.locked},
          {"audio", c.gain ? QJsonValue(QJsonObject{{"gain", *c.gain}, {"muted", c.muted}}) : QJsonValue()},
          {"editorial", c.editorial ? QJsonValue(QJsonObject{{"missing_reference", c.missing_reference},
              {"markers", markers(c.markers)}}) : QJsonValue()}};
      clips.append(clip);
    }
    artboards.append(QJsonObject{{"id", text(b.id)}, {"name", text(b.name)}, {"active", b.active}, {"fps", b.fps},
        {"playback", QJsonObject{{"start", b.playback_start}, {"end", b.playback_end}}},
        {"editorial", b.editorial ? QJsonValue(QJsonObject{{"origin", b.editorial->first}, {"duration", b.editorial->second}})
                                  : QJsonValue()},
        {"markers", markers(b.markers)}, {"clips", clips},
        {"audio_output", QJsonObject{{"limiter", b.limiter}, {"ceiling", b.ceiling_db},
            {"keyed", QJsonObject{{"limiter", b.limiter_keyed}, {"ceiling", b.ceiling_keyed}}}}},
        {"truncated", b.truncated}});
  }
  return {{"artboards", artboards}, {"state", state(native.state)}};
}

struct EditorialJobs::Impl final {
  struct Job final {
    QString id, kind;  // import | export
    AutomationState source;
    QString path;
    std::stop_source stop;
    bool cancelled{};
    QJsonObject result;
    qint64 finished{-1};
#ifdef VECTO_OTIO_EDITORIAL
    std::atomic<bool> done{};
    std::optional<ui::windows::PreparedOtioImport> prepared;
    std::vector<std::string> report;
    std::size_t bytes{};
    bool written{};
    std::string error;
    std::jthread worker;  // last: joins before the members it writes are destroyed
#endif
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
    if (found == jobs.end()) throw Error("result_unavailable", "Editorial job is unknown or its 600-second retention expired");
    return found->second;
  }
#ifdef VECTO_OTIO_EDITORIAL
  QJsonObject commit(Job& job) {
    if (job.kind == "export")
      return {{"status", "completed"}, {"committed", false}, {"written", job.written}, {"path", job.path},
              {"bytes", static_cast<qint64>(job.bytes)}, {"report", lines(job.report)}};
    if (editor.automation.busy()) return failed("busy", "The desktop entered an edit while the OTIO file was prepared");
    if (editor.automation.state() != job.source)
      return failed("stale_context", "The document, history, selection or editing context changed during preparation");
    const auto artboard = job.prepared->document.artboard, first = job.prepared->document.first_clip;
    const auto result = editor.editorial.import_editorial(std::move(job.prepared->document));
    if (!result.ok) return failed("operation_failed", text(result.message));
    QJsonArray selection;
    for (const auto& id : editor.session.selection().ordered) selection.append(text(id.text()));
    return {{"status", "completed"}, {"committed", true}, {"artboard", text(artboard.text())},
            {"first_clip", first.text().empty() ? QJsonValue() : QJsonValue(text(first.text()))},
            {"selection", selection}, {"report", lines(job.prepared->report)}, {"state", state(editor.automation.state())},
            {"dirty", editor.session.dirty()}, {"history", history(true, std::string(editor.session.undo_label()))}};
  }
#endif
  void tick() {
    purge();
#ifdef VECTO_OTIO_EDITORIAL
    if (!active || !active->done.load(std::memory_order_acquire)) return;
    const auto job = active;
    active.reset();
    job->worker.join();
    if (job->cancelled) job->result = {{"status", "cancelled"}, {"committed", false}};
    else if (!job->error.empty()) job->result = failed("operation_failed", text(job->error));
    else {
      try { job->result = commit(*job); }
      catch (const std::exception& failure) { job->result = failed("operation_failed", QString::fromUtf8(failure.what())); }
    }
    job->prepared.reset();
    job->finished = clock.elapsed();
    if (job->result.value("committed").toBool() && changed) changed();
#endif
  }
};

EditorialJobs::EditorialJobs(EditorServices& editor, std::function<void()> changed)
    : impl_(std::make_unique<Impl>(editor, std::move(changed))) {}
EditorialJobs::~EditorialJobs() = default;
void EditorialJobs::tick() { impl_->tick(); }
bool EditorialJobs::owns(const QString& id) { impl_->purge(); return impl_->jobs.contains(id); }

QJsonObject EditorialJobs::submit(const QString& method, const QJsonObject& params) {
  auto& self = *impl_;
  auto& editor = self.editor;
  if (method == "editorial_edit") return editorial_edit(params, editor);
  self.tick();
  const auto expected = state(object(params, "expected"), editor.automation.state());
  const auto current = editor.automation.state();
  if (!editor.session.document_open()) return refusal(current, {"document_closed", "No document is open"});
  if (editor.automation.busy()) return refusal(current, {"busy", "Finish the active edit, audition or transaction first"});
  if (current != expected) return refusal(current, {"stale_context", "The document, history, selection or editing context changed"});
  const auto path = path_of(params);
  const bool exporting = method == "editorial_export";
  const auto* board = exporting ? board_of(editor.session.document(), params, editor.session.active_artboard_id()) : nullptr;
  if (exporting && !board) return refusal(current, {"not_found", "The artboard does not exist"});
  const bool overwrite = present(params, "overwrite") && params.value("overwrite").toBool();
  if (auto refused = exporting ? validate_otio_destination(path, overwrite) : validate_otio_source(path))
    return refusal(current, *refused);
  if (self.active) return refusal(current, {"busy", "Another editorial job is running; wait for it or cancel it"});
#ifdef VECTO_OTIO_EDITORIAL
  auto job = std::make_shared<Impl::Job>();
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->kind = exporting ? "export" : "import";
  job->source = current;
  job->path = QString::fromStdU16String(path.u16string());
  auto* raw = job.get();
  if (exporting) {
    job->worker = std::jthread([raw, document = editor.session.document(), id = board->id, token = job->stop.get_token()] {
      try {
        auto exported = otio::serialize_editorial(document, id);
        raw->report = std::move(exported.report);
        raw->written = ui::windows::write_otio_file(raw->path, exported.json, token);
        raw->bytes = exported.json.size();
      } catch (const std::exception& error) { raw->error = error.what(); }
      raw->done.store(true, std::memory_order_release);
    });
  } else {
    job->worker = std::jthread([raw, document = editor.session.document(), active = editor.session.active_artboard_id(),
                                rate = editor.timeline.active_timeline().fps, token = job->stop.get_token()] {
      try { raw->prepared = ui::windows::prepare_otio_import(raw->path, rate, document, active, token); }
      catch (const std::exception& error) { raw->error = error.what(); }
      raw->done.store(true, std::memory_order_release);
    });
  }
  self.jobs.emplace(job->id, job);
  self.active = job;
  return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", job->kind}, {"path", job->path},
          {"state", state(current)}};
#else
  return refusal(current, {"unavailable", "OpenTimelineIO is unavailable in this build"});
#endif
}

QJsonObject EditorialJobs::get(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  QJsonObject result;
  if (job->finished >= 0) result = job->result;
  else result = {{"status", "running"}, {"state", state(job->source)}};
  result["job_id"] = id;
  result["job_kind"] = "editorial";
  result["kind"] = job->kind;
  result["path"] = job->path;
  result["progress"] = QJsonObject{{"phase", job->finished >= 0 ? "finished" : job->kind == "import" ? "preparing" : "writing"}};
  result["expires_in_seconds"] = job->finished < 0 ? QJsonValue::Null
      : QJsonValue(std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000));
  return result;
}

QJsonObject EditorialJobs::cancel(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  if (job->finished < 0) { job->cancelled = true; job->stop.request_stop(); }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
