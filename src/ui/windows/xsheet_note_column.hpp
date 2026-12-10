#pragma once
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/editorial_intent.hpp"

#include <QtCore/QObject>
#include <QtCore/QRect>
#include <cstdint>
#include <functional>
#include <optional>

class QLineEdit;
class QPainter;
class QWidget;

namespace vecto::ui::windows {

// The Xsheet's Notes column: the active artboard's markers by frame, edited in
// place. Enter and Down commit and move down, Up moves up, Tab moves sideways,
// leaving the cell commits and Escape cancels.
class XsheetNoteColumn final : public QObject {
 public:
  struct Host {
    std::function<void(core::ActionResult)> command;
    // Viewport rectangle of the Notes cell at a frame; none while the column is hidden.
    std::function<std::optional<QRect>(std::int32_t frame)> cell;
    // Returns focus to the sheet and moves its cursor after an edit ends.
    std::function<void(std::int32_t frames, int columns)> leave;
  };
  XsheetNoteColumn(core::EditorServices& editor, Host host, QWidget* viewport);

  [[nodiscard]] const core::EditorialMarker* note_at(std::int32_t frame) const;
  [[nodiscard]] bool editing() const noexcept;
  // Edits the note at `first` when the range is one frame, else a new note over [first, last].
  void open(std::int32_t first, std::int32_t last, const QString& text, bool select_all);
  void place();
  void commit();
  void cancel();
  void paint(QPainter& painter, QColor color, double left, int width, std::int32_t first, std::int32_t last,
             const std::function<double(double)>& row_y, int row) const;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  struct Edit {
    std::optional<core::EditorialMarker> marker;
    std::int32_t first{}, last{};
  };

  core::EditorServices& editor_;
  Host host_;
  QLineEdit* editor_widget_{};
  std::optional<Edit> edit_;
};

}  // namespace vecto::ui::windows
