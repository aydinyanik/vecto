#include "text_frame_move_regression.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

TextFrameMoveRegression exercise_text_frame_move_regression(
    ProductCanvas& canvas, core::EditorServices& editor, const core::Uuid& id) {
  TextFrameMoveRegression result;
  if (!canvas.selection_overlay().overlay_visible()) return result;
  const auto* before = editor.session.document().find_text(id);
  if (!before) return result;

  const core::Point start_position = before->transform.position;
  const auto history = editor.session.undo_size();
  const QRect frame = canvas.selection_overlay().selection_geometry();
  const QPointF frame_center_before = frame.center();
  // Stay clear of resize handles and the pivot while exercising the blank frame interior.
  const QPointF start(frame.left() + frame.width() * 0.72,
                      frame.top() + frame.height() * 0.78);
  const QPointF finish = start + QPointF(23.0, 17.0);
  QMouseEvent press(QEvent::MouseButtonPress, start,
                    canvas.mapToGlobal(start.toPoint()), Qt::LeftButton,
                    Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(&canvas, &press);
  QMouseEvent move(QEvent::MouseMove, finish,
                   canvas.mapToGlobal(finish.toPoint()), Qt::NoButton,
                   Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(&canvas, &move);
  QMouseEvent release(QEvent::MouseButtonRelease, finish,
                      canvas.mapToGlobal(finish.toPoint()), Qt::LeftButton,
                      Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(&canvas, &release);
  QApplication::processEvents();

  const auto* after = editor.session.document().find_text(id);
  result.moved = after && after->transform.position != start_position &&
      editor.session.undo_size() == history + 1;
  const QPointF frame_delta =
      canvas.selection_overlay().selection_geometry().center() - frame_center_before;
  const QPointF pointer_delta = finish - start;
  result.handles_followed = result.moved &&
      std::hypot(frame_delta.x() - pointer_delta.x(),
                 frame_delta.y() - pointer_delta.y()) <= 2.0;
  if (result.moved) {
    result.undone = editor.session.undo().ok;
    canvas.submit_scene();
    canvas.update_overlays();
  }
  return result;
}

}  // namespace vecto::ui::windows
