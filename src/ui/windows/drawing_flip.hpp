#pragma once
#include "vecto/core/editor_services.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "keyboard_focus.hpp"

#include <QtCore/QElapsedTimer>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QTextEdit>
#include <optional>

namespace vecto::ui::windows {

// `,` / `.` drawing navigation shared by the canvas and the timeline. A tap
// moves to the previous/next drawing and stays there; holding the key flips
// through drawings (at most 12 per second) and returns to the editing frame
// on release, like flipping paper on a light table.
class DrawingFlip final {
 public:
  [[nodiscard]] static bool flip_key(const QKeyEvent* event) {
    return (event->key() == Qt::Key_Comma || event->key() == Qt::Key_Period) &&
        !(event->modifiers() & ~Qt::KeypadModifier);
  }
  // Text entry keeps , and . as characters, including a Node Graph card's embedded field.
  [[nodiscard]] static bool typing(QWidget* focus) {
    focus = keyboard_focus_widget(focus);
    if (!focus) return false;
    if (qobject_cast<const QLineEdit*>(focus) || qobject_cast<const QTextEdit*>(focus) ||
        qobject_cast<const QPlainTextEdit*>(focus) || qobject_cast<const QAbstractSpinBox*>(focus)) return true;
    const auto* combo = qobject_cast<const QComboBox*>(focus);
    return combo && combo->isEditable();
  }
  // Handles a press; nullopt when the event is not drawing navigation.
  std::optional<core::ActionResult> press(core::EditorServices& editor, const QKeyEvent* event) {
    if (!flip_key(event)) return std::nullopt;
    const auto direction = event->key() == Qt::Key_Comma ? -1 : 1;
    if (!event->isAutoRepeat()) {
      origin_ = editor.timeline.current_frame();
      flipping_ = false;
    } else {
      if (flipping_ && timer_.isValid() && timer_.elapsed() < 83) return core::ActionResult{true, {}};
      flipping_ = true;
    }
    timer_.start();
    auto result = editor.drawing_layers.step_to_drawing(direction);
    // Reaching either end while flipping is not an error worth reporting.
    if (flipping_ && !result.ok) return core::ActionResult{true, {}};
    return result;
  }
  // Handles a release; returns to the editing frame after a held flip.
  std::optional<core::ActionResult> release(core::EditorServices& editor, const QKeyEvent* event) {
    if (!flip_key(event) || event->isAutoRepeat() || !origin_) return std::nullopt;
    const auto origin = *origin_;
    origin_.reset();
    if (!std::exchange(flipping_, false)) return core::ActionResult{true, {}};
    return editor.timeline.set_current_frame(origin);
  }

 private:
  std::optional<std::int32_t> origin_;
  bool flipping_{};
  QElapsedTimer timer_;
};

}  // namespace vecto::ui::windows
