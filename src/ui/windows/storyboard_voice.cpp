#include "storyboard_voice.hpp"

#include "../../application/voice_speech.hpp"
#include "depth_ai_models.hpp"
#include "product_dialog.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/storyboard_voice.hpp"
#include "storyboard_voice_media.hpp"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QPointer>
#include <QtCore/QStandardPaths>

#include <atomic>
#include <cmath>
#include <exception>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>

namespace vecto::ui::windows {
namespace {

// What one shot asks for, read on the editor thread when the job starts.
struct VoiceRequest final {
  core::Uuid shot;
  QString shot_name;
  std::string dialogue, voice, source;
  double target_seconds{}, start_seconds{};
};

QString file_stem(const QString& name) {
  QString result;
  for (const auto character : name) {
    const bool plain = character.isLetterOrNumber() || character == u' ' || character == u'-' || character == u'_';
    result += plain ? character : QChar(u'_');
  }
  result = result.simplified();
  return result.isEmpty() ? QStringLiteral("Shot") : result.left(64);
}

QString seconds_text(double seconds) {
  return QString::number(seconds, 'f', 1) + QStringLiteral(" s");
}

}  // namespace

const std::vector<StoryboardVoiceChoice>& storyboard_voice_choices() {
  static const auto choices = [] {
    std::vector<StoryboardVoiceChoice> result;
    for (const auto id : application::kokoro_english_voices()) {
      const auto text = QString::fromLatin1(id.data(), qsizetype(id.size()));
      // "af_heart": a = US English, b = UK English; f = female, m = male.
      const auto accent = text.startsWith(u'b') ? QStringLiteral("UK") : QStringLiteral("US");
      const auto kind = text.size() > 1 && text[1] == u'm' ? QStringLiteral("male") : QStringLiteral("female");
      auto name = text.section(u'_', 1);
      if (!name.isEmpty()) name[0] = name[0].toUpper();
      result.push_back({text, QStringLiteral("%1 (%2, %3)").arg(name, accent, kind)});
    }
    return result;
  }();
  return choices;
}

QString storyboard_voice_label(const QString& id) {
  for (const auto& choice : storyboard_voice_choices())
    if (choice.id == id) return choice.label;
  return id;
}

QString storyboard_voice_folder(const core::EditorServices& editor) {
  const auto document = editor.references.document_path();
  if (!document.empty()) {
    const QFileInfo info(QString::fromStdU16String(document.u16string()));
    return info.absolutePath() + u'/' + info.completeBaseName() + QStringLiteral(" Voice-Over");
  }
  return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/Voice-Over");
}

struct StoryboardVoiceJob::State final {
  std::jthread worker;
  std::atomic_bool running{false};
};

StoryboardVoiceJob::StoryboardVoiceJob(core::EditorServices& editor, QObject* parent)
    : QObject(parent), editor_(editor), state_(std::make_shared<State>()) {}

StoryboardVoiceJob::~StoryboardVoiceJob() {
  cancel();
}

bool StoryboardVoiceJob::running() const noexcept {
  return state_->running;
}

void StoryboardVoiceJob::cancel() {
  if (state_->worker.joinable()) {
    state_->worker.request_stop();
    state_->worker.join();
  }
  state_->running = false;
}

bool StoryboardVoiceJob::start(const core::Uuid& board, const std::vector<core::Uuid>& shots, QWidget* dialog_parent) {
  if (running()) return false;
  const auto report = [&](QString message) {
    if (finished) finished({false, message.toStdString()}, {});
    return false;
  };
  const auto& document = editor_.session.document();
  std::vector<VoiceRequest> requests;
  std::size_t current{};
  for (const auto& shot : shots) {
    const auto* group = document.find_group(shot);
    if (!group || !group->composition || !core::shot_has_voice(*group->composition)) continue;
    const auto& intent = *group->composition;
    // An up-to-date voice would be spoken again exactly the same: keep it.
    const bool clip = !intent.voice_clip.text().empty() && document.raster.find_image(intent.voice_clip);
    if (core::shot_voice_state(intent, clip) == core::ShotVoiceState::current) {
      ++current;
      continue;
    }
    requests.push_back({shot, QString::fromStdString(group->name), intent.dialogue, intent.voice, core::shot_voice_source(intent),
                        core::shot_voice_target_seconds(intent), core::shot_voice_start(intent)});
  }
  if (requests.empty() && current > 0) return report(QStringLiteral("Every voice is already up to date"));
  if (requests.empty()) return report(QStringLiteral("Choose a Voice and write Dialogue for a shot first"));

  const auto model = installed_voice_model();
  if (!model) {
    if (!dialog_parent) {
      return report(QStringLiteral("The voice model is not installed: install Kokoro 82M (storyboard voices) in "
                                   "the AI model manager"));
    }
    const bool open = confirm_action(
        dialog_parent, QStringLiteral("Install the voice model?"),
        QStringLiteral("Voice-over uses the Kokoro voice model, a separate download of about 350 MB that runs on "
                       "this computer. Open the model manager to install it?"),
        QStringLiteral("Open Model Manager"));
    if (open) show_depth_ai_models_dialog(dialog_parent, QString::fromLatin1(kVoiceModelId));
    return false;
  }
  const auto folder = storyboard_voice_folder(editor_);
  if (!QDir().mkpath(folder)) return report(QStringLiteral("Cannot create the voice folder %1").arg(folder));

  application::VoiceInstall install;
  install.runtime_library = model->runtime_library.toStdU16String();
  install.plugin_library = model->plugin_library.toStdU16String();
  install.folder = model->folder.toStdU16String();

  state_->running = true;
  QPointer<StoryboardVoiceJob> self(this);
  const auto post = [self](auto function) {
    QMetaObject::invokeMethod(self.data(), [self, function = std::move(function)] {
      if (self) function();
    }, Qt::QueuedConnection);
  };
  if (progress) progress(QStringLiteral("Speaking 1 of %1…").arg(requests.size()));
  state_->worker = std::jthread([this, post, board, folder, install, requests = std::move(requests)](std::stop_token stop) {
    std::vector<core::ShotVoiceClip> clips;
    QStringList notes;
    std::string error;
    try {
      application::VoiceSession session(install);
      for (std::size_t index = 0; index < requests.size(); ++index) {
        if (stop.stop_requested()) throw std::runtime_error("Cancelled");
        const auto& request = requests[index];
        if (index > 0) {
          const auto text = QStringLiteral("Speaking %1 of %2…").arg(index + 1).arg(requests.size());
          post([this, text] { if (progress) progress(text); });
        }
        const auto line = session.speak(request.dialogue, request.voice, request.target_seconds, stop);
        if (!line.fits) {
          notes.push_back(QStringLiteral("%1: the dialogue needs %2 even spoken fast; the shot leaves %3 for it.")
                              .arg(request.shot_name, seconds_text(double(line.samples.size()) / application::kVoiceSampleRate),
                                   seconds_text(request.target_seconds)));
        }
        if (!line.unknown_words.empty()) {
          QStringList words;
          for (const auto& word : line.unknown_words) words.push_back(QString::fromStdString(word));
          notes.push_back(QStringLiteral("%1: spelled out %2 (not in the dictionary).")
                              .arg(request.shot_name, words.join(QStringLiteral(", "))));
        }
        // A file of this name may still be playing in a clip (and be locked): write beside it.
        const auto base = folder + u'/' + file_stem(request.shot_name) + u' ' + QString::fromStdString(request.source);
        auto path = base + QStringLiteral(".wav");
        for (int copy = 2; QFileInfo::exists(path); ++copy) path = base + QStringLiteral(" %1.wav").arg(copy);
        application::write_voice_wav(path.toStdU16String(), line.samples);
        clips.push_back({request.shot, open_voice_clip(QDir::cleanPath(path).toStdU16String(), stop), request.start_seconds,
                         request.source});
      }
    } catch (const std::exception& failure) {
      error = failure.what();
    }
    post([this, board, clips = std::move(clips), notes, error] {
      state_->running = false;
      if (progress) progress({});
      if (!error.empty()) {
        if (finished) finished({false, error}, notes);
        return;
      }
      // A shot edited while it was being spoken keeps its clip unchanged: its voice is out of date.
      std::vector<core::ShotVoiceClip> current;
      const auto& document = editor_.session.document();
      for (const auto& clip : clips) {
        const auto* group = document.find_group(clip.shot);
        if (group && group->composition && core::shot_voice_source(*group->composition) == clip.source)
          current.push_back(clip);
      }
      const auto result = editor_.artboards.apply_shot_voices(board, current);
      if (finished) finished(result, notes);
    });
  });
  return true;
}

}  // namespace vecto::ui::windows
