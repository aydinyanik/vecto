#pragma once
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtCore/QObject>
#include <QtCore/QPointF>
#include <QtCore/QRect>
#include <cstdint>
#include <functional>
#include <optional>

class QKeyEvent;
class QWheelEvent;
class QWidget;

namespace vecto::ui::windows {
class XsheetCellField;

// Sends a copy of `event` to `target`, so the copy can propagate on its own.
void forward_key(QObject* target, const QKeyEvent& event);

// The Xsheet's active drawing cell. Typing commits a drawing number, `-` or a
// phoneme; a drag that starts sideways scrubs through the drawings in one
// transaction, and one that starts vertically hands over to the sheet's selection.
class XsheetCellEditor final : public QObject {
 public:
  struct Target {
    core::Uuid layer;
    std::int32_t frame{};
  };
  struct Host {
    std::function<void(core::ActionResult)> command;
    // The sheet's navigation keys, tried before the field's own.
    std::function<bool(QKeyEvent&)> key;
    std::function<void(QWheelEvent&)> wheel;
    std::function<void()> select_begin;
    std::function<void(QPointF viewport_point, Qt::KeyboardModifiers)> select_to;
    std::function<void()> select_end;
    std::function<void()> focus_sheet;
  };
  XsheetCellEditor(core::EditorServices& editor, Host host, QWidget* viewport);

  void place(std::optional<Target> target, QRect rect, bool visible);
  [[nodiscard]] bool visible() const;
  [[nodiscard]] bool typing() const;
  // Typing or scrubbing, which keeps the cell when the playhead moves.
  [[nodiscard]] bool busy() const;
  // Applies typed text; true when nothing was typed or the entry applied. A
  // rejected entry stays typed.
  bool commit();
  void cancel();
  void focus();
  void type(const QKeyEvent& event);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  enum class Drag : std::uint8_t { none, undecided, scrub, select };
  void sync();
  void scrub_to(int drawing);
  void finish_scrub(bool commit);
  bool mouse(QEvent* event);

  core::EditorServices& editor_;
  Host host_;
  XsheetCellField* field_{};
  std::optional<Target> target_, scrub_;
  QPointF press_;
  Drag drag_{};
};

}  // namespace vecto::ui::windows
