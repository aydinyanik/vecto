#pragma once
// Storyboard voice-over from the shot flyout (docs/features/storyboard-voice.md): the speech button
// beside Voice generates the shot's voice-over (Generate Voice for that shot, one undo step; an
// up-to-date voice is kept) and plays the shot's voice clip.
#include "vecto/core/document_value_types.hpp"

#include <QtCore/QObject>
#include <QtCore/QString>

#include <functional>
#include <memory>

class QTimer;
class QWidget;

namespace vecto::audio {
class SoundAudioOutput;
}

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {

class StoryboardVoiceJob;

class StoryboardVoicePreview final : public QObject {
 public:
  StoryboardVoicePreview(core::EditorServices& editor, QObject* parent = nullptr);
  ~StoryboardVoicePreview() override;

  // What it is doing, for the flyout: "Speaking…", "Playing 2.1 s", a note or a problem, or empty
  // when idle. `alert` marks a line too long for its shot or an error.
  std::function<void(const QString& status, bool alert)> changed;
  // After Generate Voice changed the document, so the flyout can take the new state.
  std::function<void()> generated;

  // Generates `shot`'s voice-over when it is missing or out of date, then plays it. Without the
  // voice model it offers the model manager. A call while speaking or playing stops instead.
  void toggle(const core::Uuid& shot, QWidget* dialog_parent);
  [[nodiscard]] bool busy() const noexcept;
  void stop();

 private:
  void play(const core::Uuid& shot, const QString& note);
  void report(const QString& status, bool alert);

  core::EditorServices& editor_;
  StoryboardVoiceJob* job_{};
  std::unique_ptr<audio::SoundAudioOutput> output_;
  QTimer* finish_{};
  bool wanted_{};  // a generation is running for this preview; false once stopped
};

}  // namespace vecto::ui::windows
