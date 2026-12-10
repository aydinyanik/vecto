#pragma once
// Storyboard voice-over (docs/features/storyboard-voice.md): speaks each shot's Dialogue with the
// shot's Voice, fitted to the shot's length, in the background. The finished clips replace the
// shots' previous voice clips as one undo step (ArtboardCommands::apply_shot_voices).
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_value_types.hpp"

#include <QtCore/QObject>
#include <QtCore/QString>

#include <functional>
#include <memory>
#include <vector>

class QWidget;

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {

// The voices offered for a shot: Kokoro's English voices, by id ("af_heart") and by label
// ("Heart (US, female)").
struct StoryboardVoiceChoice final {
  QString id;
  QString label;
};
[[nodiscard]] const std::vector<StoryboardVoiceChoice>& storyboard_voice_choices();
[[nodiscard]] QString storyboard_voice_label(const QString& id);

// The folder generated voice files go to: "<document> Voice-Over" beside a saved document,
// else the Voice-Over folder in Vecto's local data.
[[nodiscard]] QString storyboard_voice_folder(const core::EditorServices& editor);

// One generation at a time per view. Owned by the Storyboard view.
class StoryboardVoiceJob final : public QObject {
 public:
  explicit StoryboardVoiceJob(core::EditorServices& editor, QObject* parent = nullptr);
  ~StoryboardVoiceJob() override;

  // Progress text ("Speaking 2 of 5…"), and empty when the job ends.
  std::function<void(const QString&)> progress;
  // The finished job: its result (refusals included) and notes for lines that did not fit
  // or had words spelled out.
  std::function<void(const core::ActionResult&, const QStringList& notes)> finished;

  // Starts generating `shots` of `board` (those with a Voice and Dialogue). Without the voice
  // model installed it offers the model manager (no `dialog_parent`: reports it through
  // `finished` instead). False when nothing started.
  bool start(const core::Uuid& board, const std::vector<core::Uuid>& shots, QWidget* dialog_parent);
  [[nodiscard]] bool running() const noexcept;
  void cancel();

 private:
  struct State;
  core::EditorServices& editor_;
  std::shared_ptr<State> state_;
};

}  // namespace vecto::ui::windows
