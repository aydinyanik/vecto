#pragma once
// The Storyboard's shot flyout (docs/features/painting-and-animation.md Stage 12b): a
// shot's name, timing, camera choices, Action, Dialogue and Voice in one popup. It has no
// buttons: closing it (a click outside) commits the changes as one undo step and Escape
// discards them. Tab walks the fields; past Voice it moves on to the next shot.
// With several shots it edits them together: values that differ show as mixed, and only
// what is changed applies, to every shot (name and start/end are per shot and disabled).
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/storyboard_shot.hpp"

#include <QtCore/QObject>
#include <QtCore/QPoint>
#include <QtCore/QPointer>

#include <array>
#include <functional>
#include <optional>
#include <utility>
#include <string>
#include <vector>

class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QAbstractButton;
class QComboBox;
class QToolButton;
class QWidget;

namespace vecto::ui {
class ScrubbableDoubleSpinBox;
}

namespace vecto::ui::windows {

enum class StoryboardFlyoutSection { name, timing, camera, action, dialogue };

class StoryboardShotFlyout final : public QObject {
 public:
  StoryboardShotFlyout(core::EditorServices& editor, QWidget* owner);
  ~StoryboardShotFlyout() override;

  // After each commit (or refusal), so the view can refresh and report errors.
  std::function<void(const core::ActionResult&)> committed;
  // The shot after (+1) or before (-1) `shot` in play order, or nothing at either end.
  std::function<std::optional<core::Uuid>(const core::Uuid& shot, int step)> neighbour;
  // The flyout now edits `shot` (Tab moved on), so the view can show it as current.
  std::function<void(const core::Uuid& shot)> shotChanged;

  void open(const std::vector<core::Uuid>& shots, StoryboardFlyoutSection section, QPoint global);
  [[nodiscard]] bool isOpen() const;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  struct Chip {
    QAbstractButton* button{};
    std::uint8_t value{};
  };
  void build();
  void load(const std::vector<core::Uuid>& shots);
  // `hold_notice`: while the flyout stays open (the voice button), the result is reported when it
  // closes; the application's refresh on a document change would close the open popup.
  void commit(bool hold_notice = false);
  void focus(StoryboardFlyoutSection section);
  void focusStop(int stop, int direction = 1);
  [[nodiscard]] int stopOf(QWidget* widget) const;
  void moveFocus(int step);
  void pick(std::size_t group, std::uint8_t value);
  void updateTiming(int changed);
  // Resizes the open popup to the panel after More opened or closed.
  void fitToContent();
  [[nodiscard]] double fps() const;

  core::EditorServices& editor_;
  QPointer<QWidget> owner_;
  QMenu* menu_{};
  std::array<QLabel*, core::kShotDetailCount> group_titles_{};
  QLineEdit* name_{};
  ScrubbableDoubleSpinBox* start_{};
  ScrubbableDoubleSpinBox* end_{};
  ScrubbableDoubleSpinBox* length_{};
  std::array<std::vector<Chip>, core::kShotDetailCount> chips_{};
  QPlainTextEdit* action_{};
  QPlainTextEdit* dialogue_{};
  QComboBox* voice_{};  // who speaks the dialogue (storyboard_voice.hpp); index 0 is None
  QToolButton* voice_preview_{};  // speaks the Dialogue being edited and plays it
  QLabel* voice_status_{};         // the preview's progress, length or problem
  class StoryboardVoicePreview* preview_{};
  class AttributeTabs* tabs_{};  // Camera | Lens & Edit, the Inspector's subtabs
  QWidget* panel_{};
  class QWidgetAction* host_action_{};  // holds the panel in the menu
  std::vector<std::pair<QWidget*, class ChipFlow*>> chip_rows_;  // a group's chips and their layout
  // Tab stops in order: name, start, end, length, one per chip group, action, dialogue, voice.
  std::vector<std::vector<QWidget*>> stops_;
  std::vector<core::Uuid> shots_;
  // The loaded values per shot, in frames, so only changes are committed.
  struct Loaded {
    std::string name, action, dialogue, voice;
    core::ShotDetails details{};
    long long start{}, end{};
  };
  std::vector<Loaded> loaded_;
  core::ShotDetails details_{};                          // the shown choice per group
  std::array<bool, core::kShotDetailCount> picked_{};    // groups changed in this flyout
  bool length_mixed_{};
  bool length_changed_{};
  bool action_changed_{};
  bool dialogue_changed_{};
  bool voice_changed_{};
  std::optional<core::ActionResult> held_notice_;  // reported when the flyout closes
  bool loading_{};
  bool discard_{};
};

}  // namespace vecto::ui::windows
