#include "nested_boolean_interaction_regression.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

bool NestedBooleanMoveRegression::passed() const noexcept {
return authoritative_child_moved && undo_redo;
}

NestedBooleanMoveRegression exercise_nested_boolean_operand_move(
    ProductCanvas& canvas, core::EditorServices& editor, core::Uuid child,
    core::Uuid inner, core::Uuid outer) {
  NestedBooleanMoveRegression result;
  const auto* child_transform = editor.session.document().transform_of(child);
  const auto* inner_intent = editor.session.document().find_boolean(inner);
  const auto* outer_intent = editor.session.document().find_boolean(outer);
  const auto parent_world = editor.session.document().world_matrix(inner);
  const auto parent_inverse = parent_world ? core::inverse(*parent_world) : std::nullopt;
  if (!child_transform || !inner_intent || !outer_intent || !parent_inverse) return result;
  const auto child_before = *child_transform;
  const auto inner_before = inner_intent->transform;
  const auto outer_before = outer_intent->transform;
  const auto history_before = editor.session.undo_size();
  const auto& quad = canvas.selection_overlay().selection_quad();
  const QPointF start = (quad[0] + quad[1] + quad[2] + quad[3]) * 0.25;
  const QPointF finish = start + QPointF(23.0, 17.0);
  const auto projection = core::make_canvas_projection(
      editor.frame.scene().artboard_bounds, canvas.width(), canvas.height(),
      canvas.devicePixelRatioF(), {});
  const auto start_parent = core::transform_point(
      *parent_inverse, projection.view_to_world({start.x(), start.y()}));
  const auto finish_parent = core::transform_point(
      *parent_inverse, projection.view_to_world({finish.x(), finish.y()}));
  const core::Point expected{
      child_before.position.x + finish_parent.x - start_parent.x,
      child_before.position.y + finish_parent.y - start_parent.y};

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

  const auto* moved = editor.session.document().transform_of(child);
  result.authoritative_child_moved = moved &&
      std::abs(moved->position.x - expected.x) <= 1.0e-6 &&
      std::abs(moved->position.y - expected.y) <= 1.0e-6 &&
      editor.session.document().parent_of(child) == inner &&
      editor.session.document().find_boolean(inner)->transform == inner_before &&
      editor.session.document().find_boolean(outer)->transform == outer_before &&
      editor.session.selection().primary == child && editor.session.undo_size() == history_before + 1 &&
      editor.frame.scene().items.size() == 1 &&
      editor.frame.scene().items.front().owner == outer &&
      !editor.frame.scene().items.front().stale;
  if (!result.authoritative_child_moved) return result;
  const auto moved_transform = *moved;
  const bool undo = editor.session.undo().ok &&
      *editor.session.document().transform_of(child) == child_before &&
      editor.session.selection().primary == child;
  const bool redo = editor.session.redo().ok &&
      *editor.session.document().transform_of(child) == moved_transform &&
      editor.session.selection().primary == child;
  const bool restore = editor.session.undo().ok &&
      *editor.session.document().transform_of(child) == child_before &&
      editor.frame.scene().items.size() == 1 &&
      editor.frame.scene().items.front().owner == outer &&
      !editor.frame.scene().items.front().stale;
  result.undo_redo = undo && redo && restore;
  canvas.submit_scene();
  canvas.update_overlays();
  return result;
}

}  // namespace vecto::ui::windows
