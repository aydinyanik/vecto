#pragma once
// The Actions section of Attributes › Object (GAME-003, docs/plans/game-character-runtime.md):
// the Actions of the one selected Group or Bone that is a defined character's root (GAME-046:
// a folding section, hidden on undefined objects), with Play, Loop, Rename… and Remove from
// Character per row, and New Action from Range from the Start and End fields. Rows select like
// list rows (Ctrl and Shift add); Loop on a selected row sets every selected row. Double-click
// opens the Action's clip in Edit Source, placing it at the playhead first when no clip plays it.
// Play loops the Timeline over the Action's clip (once when Loop is off) and puts the preview
// range and Loop back when it stops.
// Assignment and Loop are Action metadata, never animated (owner decision D5).
#include "vecto/core/document_value_types.hpp"

#include <QtCore/QStringList>
#include <QtWidgets/QWidget>

#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTimer;
class QVBoxLayout;
namespace vecto::core { struct EditorServices; struct ActionResult; }
namespace vecto::ui { class ScrubbableDoubleSpinBox; }

namespace vecto::ui::windows {
class AttributeListRow;

class CharacterActionsControls final : public QWidget {
 public:
  CharacterActionsControls(core::EditorServices& editor, std::function<void()> changed,
                           std::function<void(QString)> failed, QWidget* parent);
  ~CharacterActionsControls() override;
  // Visible rows (0 hides the section).
  int refresh();

 private:
  struct Row final {
    core::Uuid source;
    AttributeListRow* row{};
  };
  void rebuild_rows();
  void add_row(const core::Uuid& source);
  void press_row(const core::Uuid& source, Qt::KeyboardModifiers modifiers);
  void open_action(const core::Uuid& source);
  void toggle_play(const core::Uuid& source);
  void stop_playing();
  void row_menu(const core::Uuid& source, QWidget* anchor);
  void after(const core::ActionResult& result);
  // The first and last frame New Action uses (both shown); empty when there are none.
  [[nodiscard]] std::optional<std::pair<double, double>> new_action_frames() const;
  void update_new_action();

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid character_;
  QVBoxLayout* rows_layout_{};
  QLabel* empty_{};
  ui::ScrubbableDoubleSpinBox* start_{};
  ui::ScrubbableDoubleSpinBox* end_{};
  QPushButton* new_action_{};
  QComboBox* from_{};
  QCheckBox* new_loop_{};
  QWidget* range_{};
  QLabel* new_hint_{};
  std::vector<Row> rows_;
  // The rows' content when last built, so a refresh only rebuilds after a change.
  QStringList shown_;
  std::vector<core::Uuid> selected_;
  std::optional<core::Uuid> active_;
  // The Action Play shows and the transport settings it replaced.
  std::optional<core::Uuid> playing_;
  QTimer* playback_watch_{};
  bool restore_preview_{};
  bool restore_loop_{};
  int restore_start_{};
  int restore_end_{};
  bool range_typed_{};
  // Loop was clicked for this character, so it no longer follows the keys.
  bool loop_chosen_{};
};

}  // namespace vecto::ui::windows
