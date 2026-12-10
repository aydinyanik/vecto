#pragma once
// Print Storyboard (docs/features/painting-and-animation.md Stage 12b): a board's shot
// cards laid out on paper pages, drawn exactly as the Storyboard editor draws them, with
// the board name, the date and page numbers on every page. Saved as PDF from the dialog
// and from the automation bridge (`storyboard_pdf`) through the same writer.
#include "vecto/core/document_value_types.hpp"

#include <QtCore/QString>
#include <QtCore/QStringView>

#include <functional>
#include <optional>

class QWidget;

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {

enum class StoryboardPaper : int { a4, a3, letter, tabloid };

struct StoryboardPrintOptions final {
  StoryboardPaper paper{StoryboardPaper::a4};
  bool landscape{};
  int per_row{3};     // cards in each row, 1 to 6
  bool timing{true};  // timing and transition
  bool camera{true};  // the camera line
  bool notes{true};   // Action and Dialogue
  friend bool operator==(const StoryboardPrintOptions&, const StoryboardPrintOptions&) = default;
};

// The options last used in the dialog (a per-user preference).
[[nodiscard]] StoryboardPrintOptions storyboard_print_options();
void set_storyboard_print_options(const StoryboardPrintOptions& options);

// "a4", "a3", "letter" or "tabloid"; nothing for another token.
[[nodiscard]] std::optional<StoryboardPaper> storyboard_paper(QStringView token);

struct StoryboardPdfResult final {
  int pages{};
  int shots{};
  QString error;  // empty on success
};

// Writes the shots of `board` as a PDF at `path` (replacing it atomically). Pictures are
// rendered at print resolution on the calling thread.
[[nodiscard]] StoryboardPdfResult write_storyboard_pdf(core::EditorServices& editor, const core::Uuid& board,
                                                       const QString& path, const StoryboardPrintOptions& options);

// The Print Storyboard dialog for `board`: page, orientation, cards per row, the shown card
// lines and a page preview, then Save PDF…. `failed` receives a message when saving fails.
void print_storyboard_dialog(core::EditorServices& editor, const core::Uuid& board, QWidget* parent,
                             std::function<void(QString)> failed);

}  // namespace vecto::ui::windows
