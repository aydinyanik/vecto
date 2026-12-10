#include "automation_storyboard_voice.hpp"
#include "automation_protocol.hpp"
#include "../windows/storyboard_voice.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace vecto_desktop::automation {
namespace {
using vecto::ui::windows::StoryboardVoiceJob;
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;
constexpr qsizetype kMaximumShots = 256;

// A refusal's code from the job's message.
QString refusal_code(const QString& message) {
  if (message.contains(QStringLiteral("not installed"))) return QStringLiteral("not_available");
  if (message.contains(QStringLiteral("Choose a Voice"))) return QStringLiteral("not_applicable");
  if (message.contains(QStringLiteral("already up to date"))) return QStringLiteral("not_applicable");
  return QStringLiteral("operation_failed");
}
}  // namespace

struct StoryboardVoiceJobs::Impl final {
  struct Entry final {
    std::unique_ptr<StoryboardVoiceJob> job;
    QString board;
    QString status{QStringLiteral("running")};
    QString message, code, progress;
    QStringList notes;
    int shots{};
    qint64 finished{-1};
  };
  vecto::core::EditorServices& editor;
  QElapsedTimer clock;
  std::map<QString, Entry> jobs;
  explicit Impl(vecto::core::EditorServices& services) : editor(services) { clock.start(); }

  void harvest() {
    std::erase_if(jobs, [&](const auto& item) {
      return item.second.finished >= 0 && clock.elapsed() - item.second.finished >= kRetentionMs;
    });
  }
  Entry& find(const QString& id) {
    harvest();
    const auto found = jobs.find(id);
    if (found == jobs.end())
      throw Error("result_unavailable", "Storyboard voice job is unknown or its 600-second retention expired");
    return found->second;
  }
};

StoryboardVoiceJobs::StoryboardVoiceJobs(vecto::core::EditorServices& editor) : impl_(std::make_unique<Impl>(editor)) {}
StoryboardVoiceJobs::~StoryboardVoiceJobs() = default;
void StoryboardVoiceJobs::tick() { impl_->harvest(); }
bool StoryboardVoiceJobs::owns(const QString& id) {
  impl_->harvest();
  return impl_->jobs.contains(id);
}

QJsonObject StoryboardVoiceJobs::submit(const QJsonObject& params) {
  auto& self = *impl_;
  self.harvest();
  const auto& document = self.editor.session.document();
  const auto target = string(params, "board").toStdString();
  const auto& boards = document.artboards();
  const auto board = std::ranges::find_if(boards, [&](const auto& b) { return b.id.text() == target; });
  if (board == boards.end()) throw Error("not_found", "The board does not exist");
  const auto all = self.editor.artboards.storyboard_shots(board->id);

  // `shots`: shot IDs of the board; absent or null: every shot (those with a Voice and Dialogue speak).
  std::vector<vecto::core::Uuid> shots;
  if (params.contains("shots") && !params.value("shots").isNull()) {
    if (!params.value("shots").isArray()) throw Error("invalid_request", "shots is an array of shot IDs");
    const auto array = params.value("shots").toArray();
    if (array.size() > kMaximumShots) throw Error("limit_exceeded", "Name at most 256 shots");
    for (const auto& value : array) {
      if (!value.isString()) throw Error("invalid_request", "shots is an array of shot IDs");
      const auto wanted = value.toString().toStdString();
      const auto found = std::ranges::find_if(all, [&](const auto& id) { return id.text() == wanted; });
      if (found == all.end()) throw Error("not_found", "A shot is not on the board");
      if (std::ranges::find(shots, *found) != shots.end()) throw Error("invalid_request", "Name each shot once");
      shots.push_back(*found);
    }
  } else {
    shots = all;
  }

  for (const auto& [id, entry] : self.jobs)
    if (entry.finished < 0) throw Error("busy", "Storyboard voices are already being generated");
  // Bounded retention: the oldest finished jobs make room.
  while (self.jobs.size() >= kRetained) {
    const auto oldest = std::ranges::min_element(self.jobs, {}, [](const auto& item) { return item.second.finished; });
    self.jobs.erase(oldest);
  }

  const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  auto& entry = self.jobs[id];
  entry.board = text(board->id.text());
  entry.shots = int(shots.size());
  entry.job = std::make_unique<StoryboardVoiceJob>(self.editor);
  // Map nodes keep their address, and the entry owns the job that calls back into it.
  auto* state = &entry;
  auto* clock = &self.clock;
  entry.job->progress = [state](const QString& progress) { state->progress = progress; };
  entry.job->finished = [state, clock](const vecto::core::ActionResult& result, const QStringList& notes) {
    const auto message = QString::fromStdString(result.message);
    state->status = result.ok ? QStringLiteral("completed") : QStringLiteral("failed");
    if (!result.ok && message == QStringLiteral("Cancelled")) state->status = QStringLiteral("cancelled");
    state->message = message;
    state->code = result.ok ? QString{} : refusal_code(message);
    state->notes = notes;
    state->finished = clock->elapsed();
  };
  if (!entry.job->start(board->id, shots, nullptr)) {
    const auto message = entry.message.isEmpty() ? QStringLiteral("Voice-over could not start") : entry.message;
    const auto code = entry.code.isEmpty() ? QStringLiteral("operation_failed") : entry.code;
    self.jobs.erase(id);
    throw Error(code, message.toStdString().c_str());
  }
  // `status` is the submission's own outcome: `job_status` says the voices are not finished yet.
  return {{"status", "completed"}, {"committed", false}, {"job_id", id}, {"job_status", "running"},
          {"board", entry.board}, {"shots", entry.shots}};
}

QJsonObject StoryboardVoiceJobs::get(const QString& id) {
  auto& self = *impl_;
  const auto& entry = self.find(id);
  const bool finished = entry.finished >= 0;
  QJsonObject result{{"status", entry.status}, {"job_id", id}, {"job_kind", "storyboard_voice"}, {"board", entry.board},
                     {"shots", entry.shots}, {"notes", QJsonArray::fromStringList(entry.notes)}};
  result["progress"] = QJsonObject{{"phase", finished ? QStringLiteral("finished") : QStringLiteral("speaking")},
                                   {"text", entry.progress}};
  if (entry.status == QStringLiteral("completed")) result["committed"] = true;
  // The newest state, so a client's next guarded edit follows the Generate Voice commit.
  if (finished) result["state"] = state(self.editor.automation.state());
  if (entry.status == QStringLiteral("failed")) {
    result["code"] = entry.code;
    result["message"] = entry.message;
  }
  result["expires_in_seconds"] = !finished ? QJsonValue::Null
      : QJsonValue(std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - entry.finished)) / 1000));
  return result;
}

QJsonObject StoryboardVoiceJobs::cancel(const QString& id) {
  auto& entry = impl_->find(id);
  if (entry.finished < 0) entry.job->cancel();
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
