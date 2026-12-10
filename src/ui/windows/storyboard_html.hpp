#pragma once
// Storyboard HTML export (docs/features/painting-and-animation.md Stage 12b): every shot of a
// board rendered through the output pipeline as a browser-playable video (or a still), a poster
// picture per shot and an interactive page (index.html) that plays them, written into a folder.
// Started from the Print Storyboard dialog and from the automation bridge (`storyboard_html`).
#include "vecto/core/document_value_types.hpp"

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QStringView>

#include <functional>
#include <memory>
#include <optional>

class QWidget;

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {

enum class StoryboardHtmlShots : int { videos, stills };
enum class StoryboardHtmlSize : int { up_to_1280, half, full };

struct StoryboardHtmlOptions final {
  QString folder;  // absolute; created when missing
  StoryboardHtmlShots shots{StoryboardHtmlShots::videos};
  StoryboardHtmlSize size{StoryboardHtmlSize::up_to_1280};
  bool sound{true};  // each video carries its shot's audio
  bool open{true};   // open index.html in the system browser when done
  friend bool operator==(const StoryboardHtmlOptions&, const StoryboardHtmlOptions&) = default;
};

// The options last used in the dialog (a per-user preference, storyboard/html/*).
[[nodiscard]] StoryboardHtmlOptions storyboard_html_options();
void set_storyboard_html_options(const StoryboardHtmlOptions& options);

// "videos" or "stills"; "full", "half" or "1280". Nothing for another token.
[[nodiscard]] std::optional<StoryboardHtmlShots> storyboard_html_shots(QStringView token);
[[nodiscard]] std::optional<StoryboardHtmlSize> storyboard_html_size(QStringView token);

// One export running in the background. start() captures every shot on the calling (editor)
// thread; a worker thread renders them one shot at a time through run_output_batch, then
// writes index.html last. A failed or cancelled export writes no index.html.
class StoryboardHtmlExport final {
 public:
  enum class State : int { running, completed, failed, cancelled };

  // Throws std::runtime_error with a message for the user when the export cannot start.
  [[nodiscard]] static std::shared_ptr<StoryboardHtmlExport> start(core::EditorServices& editor,
                                                                   const core::Uuid& board,
                                                                   const StoryboardHtmlOptions& options);
  ~StoryboardHtmlExport();
  StoryboardHtmlExport(const StoryboardHtmlExport&) = delete;
  StoryboardHtmlExport& operator=(const StoryboardHtmlExport&) = delete;

  void cancel();
  [[nodiscard]] State state() const;
  [[nodiscard]] QString message() const;  // why it failed; empty otherwise
  [[nodiscard]] int shot_count() const;
  [[nodiscard]] int shots_done() const;
  [[nodiscard]] double progress() const;  // 0 to 1
  [[nodiscard]] QString index_path() const;
  [[nodiscard]] QStringList files() const;  // written so far; index.html last
  // Shots whose video shows a contiguous source range in place of the exact frames the
  // board shows (speed other than 1, holds or loops): their names.
  [[nodiscard]] QStringList approximate_shots() const;
  [[nodiscard]] const StoryboardHtmlOptions& options() const;

  struct Impl;

 private:
  explicit StoryboardHtmlExport(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

// The Export Storyboard HTML dialog for `board`: folder, shots as videos or stills, size, sound
// and opening the page. Export starts the background export with a progress window. False when
// the dialog was cancelled. `failed` receives a message when the export cannot start or fails.
bool storyboard_html_dialog(core::EditorServices& editor, const core::Uuid& board, QWidget* parent,
                            std::function<void(QString)> failed);

}  // namespace vecto::ui::windows
