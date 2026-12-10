#include "storyboard_voice_preview.hpp"

#include "audio/sound_audio_output.hpp"
#include "storyboard_voice.hpp"
#include "vecto/core/artboard_composition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/sound_effector.hpp"
#include "vecto/core/storyboard_voice.hpp"

#include <QtCore/QFile>
#include <QtCore/QTimer>

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

namespace vecto::ui::windows {
namespace {

std::uint32_t read_u32(const QByteArray& bytes, qsizetype at) {
  std::uint32_t value{};
  for (int i = 0; i < 4; ++i) value |= std::uint32_t(std::uint8_t(bytes[at + i])) << (8 * i);
  return value;
}

std::uint16_t read_u16(const QByteArray& bytes, qsizetype at) {
  return std::uint16_t(std::uint8_t(bytes[at]) | (std::uint8_t(bytes[at + 1]) << 8));
}

// The preview player plays PCM held in memory (a streamed clip would be silent): the whole WAV
// file, read once. Voice-over files are a few hundred kilobytes.
std::optional<core::SoundAudioData> read_wav(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || file.size() > qint64(64) * 1024 * 1024) return std::nullopt;
  const auto bytes = file.readAll();
  if (bytes.size() < 12 || std::memcmp(bytes.constData(), "RIFF", 4) != 0 || std::memcmp(bytes.constData() + 8, "WAVE", 4) != 0)
    return std::nullopt;
  core::SoundAudioData data;
  bool format = false;
  for (qsizetype at = 12; at + 8 <= bytes.size();) {
    const auto size = qsizetype(read_u32(bytes, at + 4));
    const auto body = at + 8;
    if (size < 0 || body + size > bytes.size()) break;
    if (std::memcmp(bytes.constData() + at, "fmt ", 4) == 0 && size >= 16) {
      data.pcm_format = read_u16(bytes, body);
      data.channels = read_u16(bytes, body + 2);
      data.sample_rate = read_u32(bytes, body + 4);
      data.pcm_bits = read_u16(bytes, body + 14);
      format = true;
    } else if (std::memcmp(bytes.constData() + at, "data", 4) == 0) {
      data.pcm.assign(bytes.constData() + body, bytes.constData() + body + size);
    }
    at = body + size + (size & 1);
  }
  const auto frame = std::size_t(data.channels) * (data.pcm_bits / 8);
  if (!format || !data.sample_rate || !frame || data.pcm.empty()) return std::nullopt;
  data.duration = double(data.pcm.size() / frame) / double(data.sample_rate);
  return data;
}

}  // namespace

StoryboardVoicePreview::StoryboardVoicePreview(core::EditorServices& editor, QObject* parent)
    : QObject(parent), editor_(editor), job_(new StoryboardVoiceJob(editor, this)),
      output_(std::make_unique<audio::SoundAudioOutput>()), finish_(new QTimer(this)) {
  finish_->setSingleShot(true);
  connect(finish_, &QTimer::timeout, this, [this] {
    output_->stop();
    report({}, false);
  });
  job_->progress = [this](const QString& text) {
    if (wanted_ && !text.isEmpty()) report(text, false);
  };
}

StoryboardVoicePreview::~StoryboardVoicePreview() {
  wanted_ = false;
  job_->cancel();
}

bool StoryboardVoicePreview::busy() const noexcept {
  return wanted_ || finish_->isActive();
}

void StoryboardVoicePreview::report(const QString& status, bool alert) {
  if (changed) changed(status, alert);
}

void StoryboardVoicePreview::stop() {
  wanted_ = false;
  job_->cancel();
  finish_->stop();
  output_->stop();
  report({}, false);
}

void StoryboardVoicePreview::toggle(const core::Uuid& shot, QWidget* dialog_parent) {
  if (busy()) {
    stop();
    return;
  }
  const auto& document = editor_.session.document();
  const auto* group = document.find_group(shot);
  const auto* board = document.owning_artboard(shot);
  if (!group || !group->composition || !board) return;
  const auto& intent = *group->composition;
  if (!core::shot_has_voice(intent)) {
    report(QStringLiteral("Choose a Voice and write Dialogue first"), true);
    return;
  }
  const bool clip = !intent.voice_clip.text().empty() && document.raster.find_image(intent.voice_clip);
  if (core::shot_voice_state(intent, clip) == core::ShotVoiceState::current) {
    play(shot, {});
    return;
  }
  wanted_ = true;
  job_->finished = [this, shot](const core::ActionResult& result, const QStringList& notes) {
    if (!wanted_) return;
    wanted_ = false;
    if (!result.ok) {
      report(QString::fromStdString(result.message), true);
      return;
    }
    if (generated) generated();
    // The job's note names the shot; the flyout already shows which shot it is.
    auto note = notes.isEmpty() ? QString{} : notes.front().section(QStringLiteral(": "), 1);
    play(shot, note);
  };
  report(QStringLiteral("Speaking…"), false);
  if (!job_->start(board->id, {shot}, dialog_parent)) wanted_ = false;
}

void StoryboardVoicePreview::play(const core::Uuid& shot, const QString& note) {
  const auto& document = editor_.session.document();
  const auto* group = document.find_group(shot);
  const auto* clip = group && group->composition ? document.raster.find_image(group->composition->voice_clip) : nullptr;
  if (!clip) {
    report(QStringLiteral("The shot has no voice clip"), true);
    return;
  }
  auto data = read_wav(QString::fromStdString(clip->locator));
  if (!data) {
    report(QStringLiteral("The voice file cannot be read"), true);
    return;
  }
  std::string error;
  if (!output_->start(error)) {
    report(error.empty() ? QStringLiteral("The sound output cannot start") : QString::fromStdString(error), true);
    return;
  }
  const double seconds = data->duration;
  core::SoundAudioIntent intent;
  intent.trim_start = 0;
  intent.trim_end = seconds;
  intent.loop = false;
  output_->follow(std::make_shared<const core::SoundAudioData>(std::move(*data)), intent, 0, true);
  finish_->start(int(seconds * 1000) + 250);
  report(note.isEmpty() ? QStringLiteral("Playing %1 s").arg(seconds, 0, 'f', 1) : note, !note.isEmpty());
}

}  // namespace vecto::ui::windows
