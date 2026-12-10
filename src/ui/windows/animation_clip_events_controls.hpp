#pragma once
// GAME-031: the Events section at the end of the clip Attributes. It lists the events of the one
// selected clip's Action (its source) and edits them through the Timeline's event commands: rows
// with a "..." menu (Rename..., Delete), Frame, Integer, Number and Text for the selected events,
// Add Event and Events from Markers. Events are never keyed (owner decision D5).
#include "../numeric_field.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/editor_services.hpp"

#include <functional>
#include <optional>
#include <vector>

#include <QtCore/QStringList>
#include <QtWidgets/QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace vecto::ui::windows {

class AttributeListRow;

// The events selected in the Events section, so the Clips lanes draw their ticks in the
// clip-selection colour. Interface state only; never saved.
[[nodiscard]] const std::vector<core::Uuid>& selected_animation_events() noexcept;

class AnimationClipEventsControls final : public QWidget {
 public:
  AnimationClipEventsControls(core::EditorServices& editor, std::function<void()> changed,
                              std::function<void(QString)> failed, QWidget* parent = nullptr);

  // Shows the section for one selected clip with a source; hides it otherwise.
  void refresh(const std::vector<core::Uuid>& clips);

 private:
  struct Row final {
    core::Uuid event;
    AttributeListRow* row{};
  };
  void rebuild_rows();
  void add_row(const core::AnimationEvent& event);
  void press_row(const core::Uuid& id, Qt::KeyboardModifiers modifiers);
  void row_menu(const core::Uuid& id, QWidget* anchor);
  // The selection when the row is selected, otherwise the row alone.
  [[nodiscard]] std::vector<core::Uuid> acted_on(const core::Uuid& id) const;
  void refresh_fields();
  // Writes a typed Text to the selected events.
  void commit_text();
  // Applies one edit to the selected events: one undo step.
  void edit(const core::AnimationEventEdit& change);
  void after(const core::ActionResult& result);
  // Repaints the ticks after a selection change.
  void selection_changed();
  [[nodiscard]] const core::AnimationSource* source() const;

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::optional<core::Uuid> clip_;
  std::optional<core::Uuid> source_;
  std::optional<core::Uuid> active_;
  std::vector<Row> rows_;
  QStringList shown_;
  QVBoxLayout* rows_layout_{};
  QLabel* empty_{};
  QWidget* fields_{};
  ui::ScrubbableDoubleSpinBox* frame_{};
  ui::ScrubbableDoubleSpinBox* integer_{};
  ui::ScrubbableDoubleSpinBox* number_{};
  QLineEdit* text_{};
  QPushButton* add_{};
  QPushButton* from_markers_{};
  bool refreshing_{};
  // Fields changed by the user since the last refresh; only those are written.
  bool frame_dirty_{};
  bool integer_dirty_{};
  bool number_dirty_{};
};

}  // namespace vecto::ui::windows
