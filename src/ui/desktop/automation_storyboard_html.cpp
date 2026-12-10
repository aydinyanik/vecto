#include "automation_storyboard_html.hpp"
#include "automation_protocol.hpp"
#include "../windows/storyboard_html.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <algorithm>
#include <map>
#include <string>

namespace vecto_desktop::automation {
namespace {
using vecto::ui::windows::StoryboardHtmlExport;
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;

bool flag(const QJsonObject& o, const QString& key, bool fallback) {
  if (!o.contains(key) || o.value(key).isNull()) return fallback;
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a boolean");
  return o.value(key).toBool();
}

QString status_name(StoryboardHtmlExport::State state) {
  switch (state) {
    case StoryboardHtmlExport::State::running: return QStringLiteral("running");
    case StoryboardHtmlExport::State::completed: return QStringLiteral("completed");
    case StoryboardHtmlExport::State::failed: return QStringLiteral("failed");
    case StoryboardHtmlExport::State::cancelled: return QStringLiteral("cancelled");
  }
  return QStringLiteral("failed");
}
}  // namespace

struct StoryboardHtmlJobs::Impl final {
  struct Entry final {
    std::shared_ptr<StoryboardHtmlExport> job;
    QString board;
    qint64 finished{-1};
  };
  vecto::core::EditorServices& editor;
  QElapsedTimer clock;
  std::map<QString, Entry> jobs;
  explicit Impl(vecto::core::EditorServices& services) : editor(services) { clock.start(); }

  void harvest() {
    for (auto& [id, entry] : jobs)
      if (entry.finished < 0 && entry.job->state() != StoryboardHtmlExport::State::running)
        entry.finished = clock.elapsed();
    std::erase_if(jobs, [&](const auto& item) {
      return item.second.finished >= 0 && clock.elapsed() - item.second.finished >= kRetentionMs;
    });
  }
  Entry& find(const QString& id) {
    harvest();
    const auto found = jobs.find(id);
    if (found == jobs.end())
      throw Error("result_unavailable", "Storyboard HTML job is unknown or its 600-second retention expired");
    return found->second;
  }
};

StoryboardHtmlJobs::StoryboardHtmlJobs(vecto::core::EditorServices& editor) : impl_(std::make_unique<Impl>(editor)) {}
StoryboardHtmlJobs::~StoryboardHtmlJobs() = default;
void StoryboardHtmlJobs::tick() { impl_->harvest(); }
bool StoryboardHtmlJobs::owns(const QString& id) {
  impl_->harvest();
  return impl_->jobs.contains(id);
}

QJsonObject StoryboardHtmlJobs::submit(const QJsonObject& params) {
  using namespace vecto::ui::windows;
  auto& self = *impl_;
  self.harvest();
  const auto& document = self.editor.session.document();
  const auto target = string(params, "board").toStdString();
  const auto& boards = document.artboards();
  const auto board = std::ranges::find_if(boards, [&](const auto& b) { return b.id.text() == target; });
  if (board == boards.end()) throw Error("not_found", "The board does not exist");

  const auto folder_value = params.value("folder");
  if (!folder_value.isString() || folder_value.toString().isEmpty() || folder_value.toString().toUtf8().size() > 4096)
    throw Error("invalid_request", "folder is a nonempty string of at most 4096 bytes");
  if (!QDir::isAbsolutePath(folder_value.toString())) throw Error("invalid_path", "folder must be an absolute path");

  StoryboardHtmlOptions options;
  options.folder = QDir::cleanPath(folder_value.toString());
  if (params.contains("shots") && !params.value("shots").isNull()) {
    const auto shots = storyboard_html_shots(string(params, "shots", 16));
    if (!shots) throw Error("invalid_request", "shots is videos or stills");
    options.shots = *shots;
  }
  if (params.contains("size") && !params.value("size").isNull()) {
    const auto size = storyboard_html_size(string(params, "size", 16));
    if (!size) throw Error("invalid_request", "size is full, half or 1280");
    options.size = *size;
  }
  options.sound = flag(params, "sound", true);
  options.open = flag(params, "open", false);

  for (const auto& [id, entry] : self.jobs)
    if (entry.finished < 0) throw Error("busy", "A storyboard HTML export is already running");
  // Bounded retention: the oldest finished jobs make room.
  while (self.jobs.size() >= kRetained) {
    const auto oldest = std::ranges::min_element(self.jobs, {}, [](const auto& item) { return item.second.finished; });
    self.jobs.erase(oldest);
  }
  std::shared_ptr<StoryboardHtmlExport> job;
  try {
    job = StoryboardHtmlExport::start(self.editor, board->id, options);
  } catch (const std::exception& error) {
    const std::string message = error.what();
    throw Error(message.find("no shots") != std::string::npos ? "not_applicable" : "operation_failed",
                message.c_str());
  }
  const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  self.jobs.emplace(id, Impl::Entry{job, text(board->id.text())});
  // `status` is the submission's own outcome: `job_status` says the export itself has not finished.
  return {{"status", "completed"}, {"committed", false}, {"job_id", id}, {"job_status", "running"},
          {"board", text(board->id.text())}, {"folder", options.folder}, {"index", job->index_path()},
          {"shots", job->shot_count()}, {"approximate_shots", QJsonArray::fromStringList(job->approximate_shots())}};
}

QJsonObject StoryboardHtmlJobs::get(const QString& id) {
  auto& self = *impl_;
  const auto& entry = self.find(id);
  const auto& job = *entry.job;
  const auto state = job.state();
  const bool finished = entry.finished >= 0;
  QJsonObject result{{"status", status_name(state)}, {"job_id", id}, {"job_kind", "storyboard_html"},
                     {"board", entry.board}};
  result["progress"] = QJsonObject{{"phase", finished ? "finished" : "rendering"},
                                   {"completed", job.shots_done()}, {"total", job.shot_count()},
                                   {"fraction", job.progress()}};
  result["files"] = QJsonArray::fromStringList(job.files());
  result["approximate_shots"] = QJsonArray::fromStringList(job.approximate_shots());
  if (state == StoryboardHtmlExport::State::completed) result["index"] = job.index_path();
  if (state == StoryboardHtmlExport::State::failed) {
    result["code"] = "operation_failed";
    result["message"] = job.message();
  }
  result["expires_in_seconds"] = !finished ? QJsonValue::Null
      : QJsonValue(std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - entry.finished)) / 1000));
  return result;
}

QJsonObject StoryboardHtmlJobs::cancel(const QString& id) {
  impl_->find(id).job->cancel();
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
