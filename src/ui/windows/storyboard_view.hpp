#pragma once
// The Storyboard bottom-panel editor (docs/features/painting-and-animation.md Stage 12b).

#include "vecto/core/action_result.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/editor_services.hpp"

#include <QtCore/QPoint>
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <utility>
#include <vector>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QToolButton;

namespace vecto::ui::windows {

class DrawingThumbnails;
class StoryboardShotFlyout;
enum class StoryboardCardPart;

// A board's shots (its Artboard Instances) as cards in play order: each card shows the
// shot's picture edge to edge, then its title, timing, camera line, Action and Dialogue
// (storyboard_card.hpp). The board is the active artboard, or stays the last board while
// one of its shots is open.
//  - Cards select like Object Manager rows: Ctrl adds or removes, Shift selects a range.
//  - Clicking a picture selects the shot's artboard (Object Manager), opens and frames it.
//  - Clicking the title or the Action edits it in place; clicking the timing, camera or
//    Dialogue line opens the shot flyout on that section.
//  - Enter, the Edit button and the context menu's Edit open the flyout for every selected
//    shot (multi-editing); the context menu also copies and pastes a shot's camera settings.
//  - Dragging a card reorders the shots; artboards dropped from the Object Manager
//    become shots; New Shot creates and opens one.
// The header holds the board name, the shot count and total time, New Shot, the card
// size (S/M/L), Generate Voice, HTML export, Print and the time display settings.
class StoryboardView final : public QWidget {
 public:
  StoryboardView(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> error,
                 QWidget* parent = nullptr);
  ~StoryboardView() override;
  void refresh();
  // Frames an opened shot's artboard on the canvas.
  std::function<void(const core::Uuid&)> frameArtboard;
  // Selects an artboard in the Object Manager, opens and frames it (a picture click).
  std::function<void(const core::Uuid&)> revealArtboard;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void buildHeader(class QVBoxLayout* column);
  void buildSettings(QToolButton* button);
  void reorder();
  void click(int row, StoryboardCardPart part, QPoint global);
  void editSelected(QPoint global);
  void showMenu(QPoint global);
  void copySettings();
  void pasteSettings();
  [[nodiscard]] std::vector<core::Uuid> selectedShots() const;
  void editName(int row);
  void editAction(int row);
  void finishInlineEdit(bool commit);
  void openShot(const core::Uuid& shot);
  void addNewShot();
  // Speaks the selected shots' Dialogue (every shot's when none is selected) in the background.
  void generateVoices();
  void setCardSize(int size);
  void layoutCards();
  [[nodiscard]] core::Uuid shotAt(int row) const;
  [[nodiscard]] std::optional<int> rowOf(const core::Uuid& shot) const;
  [[nodiscard]] double pictureAspect() const;
  [[nodiscard]] QRect cardRect(int row) const;
  void report(const core::ActionResult& result);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> error_;
  DrawingThumbnails* thumbnails_{};
  StoryboardShotFlyout* flyout_{};
  class StoryboardVoiceJob* voice_job_{};
  QToolButton* voice_button_{};
  QString voice_progress_;  // shown instead of the summary while voices are generated
  QListWidget* cards_{};
  QLabel* empty_{};
  QLabel* board_label_{};
  QLabel* summary_{};
  QLineEdit* name_editor_{};
  QPlainTextEdit* action_editor_{};
  core::Uuid inline_shot_;
  // Shots just added (New Shot, a drop): selected instead of the previous selection.
  std::vector<core::Uuid> select_next_;
  core::Uuid board_;
  int card_size_{1};  // 0 small, 1 medium, 2 large
  QPoint press_;
  Qt::KeyboardModifiers press_modifiers_{};
  // The shot under the pointer's picture and how far across it is (hover scrubbing).
  std::optional<std::pair<core::Uuid, double>> hover_;
  bool refreshing_{};
  // From a double-click on the cards until its release: no drag, no second click.
  bool double_click_held_{};
};

}  // namespace vecto::ui::windows
