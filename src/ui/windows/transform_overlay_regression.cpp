#include "transform_overlay_regression.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

RotatedTransformOverlayRegression exercise_rotated_transform_overlay_regression(
    ProductCanvas& canvas, core::EditorServices& editor, core::Uuid id, double starting_rotation) {
  RotatedTransformOverlayRegression result;
  const auto history_before_rotation = editor.session.undo_size();
  if (!editor.session.begin_transaction("Rotated transform-box regression").ok) return result;
  if (!editor.properties.stream_properties({
          {std::string(core::kTransformRotation), starting_rotation + 31.0}}).ok) {
    (void)editor.session.cancel_transaction();
    return result;
  }
  (void)editor.session.commit_transaction();
  canvas.submit_scene();
  canvas.update_overlays();

  const auto near_point = [](QPointF first, QPointF second, double tolerance = 2.0) {
    return std::hypot(first.x() - second.x(), first.y() - second.y()) <= tolerance;
  };
  const auto quad_center = [](const SelectionQuad& quad) {
    return (quad[0] + quad[1] + quad[2] + quad[3]) * 0.25;
  };
  const auto send_drag = [&](std::size_t handle_index, QPointF target,
                             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    const auto handle = canvas.transform_handle_geometry(handle_index);
    if (!handle) return false;
    const QPointF start = handle->center();
    QMouseEvent press(QEvent::MouseButtonPress, start,
                      canvas.mapToGlobal(start.toPoint()), Qt::LeftButton,
                      Qt::LeftButton, modifiers);
    QApplication::sendEvent(&canvas, &press);
    QMouseEvent move(QEvent::MouseMove, target, canvas.mapToGlobal(target.toPoint()),
                     Qt::NoButton, Qt::LeftButton, modifiers);
    QApplication::sendEvent(&canvas, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, target,
                        canvas.mapToGlobal(target.toPoint()), Qt::LeftButton,
                        Qt::NoButton, modifiers);
    QApplication::sendEvent(&canvas, &release);
    return true;
  };
  const auto undo_drag = [&] {
    (void)editor.session.undo();
    canvas.submit_scene();
    canvas.update_overlays();
  };

  const auto initial_quad = canvas.selection_overlay().selection_quad();
  result.oriented_box = std::abs(initial_quad[1].y() - initial_quad[0].y()) > 2.0 &&
      std::abs(initial_quad[3].x() - initial_quad[0].x()) > 2.0;
  std::array<QCursor, 10> cursors{};
  bool cursor_samples = true;
  for (std::size_t index = 0; index < cursors.size(); ++index) {
    const auto geometry = canvas.transform_handle_geometry(index);
    if (!geometry) { cursor_samples = false; break; }
    const QPointF position = geometry->center();
    QMouseEvent hover(QEvent::MouseMove, position, canvas.mapToGlobal(position.toPoint()),
                      Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&canvas, &hover);
    cursors[index] = canvas.cursor();
  }
  result.appropriate_cursors = cursor_samples &&
      std::ranges::all_of(cursors.begin(), cursors.begin() + 8,
                          [](const QCursor& cursor) { return cursor != system_cursor(Qt::ArrowCursor); }) &&
      cursors[0] == cursors[4] && cursors[1] == cursors[5] &&
      cursors[2] == cursors[6] && cursors[3] == cursors[7] &&
      cursors[8].shape() == Qt::BitmapCursor && cursors[9] == system_cursor(Qt::SizeAllCursor);
  QPointF local_x = ((initial_quad[1] + initial_quad[2]) -
                     (initial_quad[3] + initial_quad[0])) * 0.5;
  const qreal x_length = std::hypot(local_x.x(), local_x.y());
  if (x_length > 1.0e-6) local_x /= x_length;

  const auto* rectangle_before = editor.session.document().find_primitive(id);
  const auto* transform_before = editor.session.document().transform_of(id);
  const double width_before = rectangle_before ? rectangle_before->width : 0.0;
  const double height_before = rectangle_before ? rectangle_before->height : 0.0;
  const double scale_before = transform_before ? transform_before->scale.x : 0.0;

  if (x_length > 1.0e-6) {
    const QPointF left_before = (initial_quad[3] + initial_quad[0]) * 0.5;
    if (const auto east = canvas.transform_handle_geometry(3);
        east && send_drag(3, east->center() + local_x * 24.0)) {
      const auto* rectangle_after = editor.session.document().find_primitive(id);
      const auto* transform_after = editor.session.document().transform_of(id);
      result.local_axis_resize =
          (rectangle_after && rectangle_after->width != width_before) ||
          (transform_after && transform_after->scale.x != scale_before);
      const auto resized_quad = canvas.selection_overlay().selection_quad();
      result.opposite_anchor_fixed = near_point(
          left_before, (resized_quad[3] + resized_quad[0]) * 0.5);
      undo_drag();
    }

    const auto corner_quad = canvas.selection_overlay().selection_quad();
    if (const auto south_east = canvas.transform_handle_geometry(4);
        south_east && send_drag(4, south_east->center() + local_x * 28.0)) {
      const auto* resized = editor.session.document().find_primitive(id);
      result.unconstrained_corner = resized &&
          std::abs(resized->width - width_before) > 1.0e-6 &&
          std::abs(resized->height - height_before) <= 1.0e-6 &&
          near_point(corner_quad[0], canvas.selection_overlay().selection_quad()[0]);
      undo_drag();
    }

    const auto center_before = quad_center(canvas.selection_overlay().selection_quad());
    if (const auto east = canvas.transform_handle_geometry(3);
        east && send_drag(3, east->center() + local_x * 20.0, Qt::AltModifier)) {
      const auto* resized = editor.session.document().find_primitive(id);
      result.alt_center_resize = resized && resized->width != width_before &&
          near_point(center_before, quad_center(canvas.selection_overlay().selection_quad()));
      undo_drag();
    }

    if (const auto south_east = canvas.transform_handle_geometry(4);
        south_east && send_drag(4, south_east->center() + local_x * 24.0,
                               Qt::ShiftModifier)) {
      const auto* resized = editor.session.document().find_primitive(id);
      if (resized && width_before > 0.0 && height_before > 0.0) {
        result.shift_proportional = std::abs(
            resized->width / width_before - resized->height / height_before) <= 1.0e-6;
      }
      undo_drag();
    }
  }

  const auto matrix_near = [](core::AffineTransform first, core::AffineTransform second) {
    constexpr double tolerance = 1.0e-7;
    return std::abs(first.a - second.a) <= tolerance &&
        std::abs(first.b - second.b) <= tolerance &&
        std::abs(first.c - second.c) <= tolerance &&
        std::abs(first.d - second.d) <= tolerance &&
        std::abs(first.tx - second.tx) <= tolerance &&
        std::abs(first.ty - second.ty) <= tolerance;
  };
  const auto matrix_before = editor.session.document().world_matrix(id);
  const auto* pivot_before = editor.session.document().transform_of(id);
  const core::Point origin_before = pivot_before ? pivot_before->origin : core::Point{};
  if (const auto pivot = canvas.transform_handle_geometry(9);
      matrix_before && pivot && send_drag(9, pivot->center() + QPointF(18.0, 11.0))) {
    const auto matrix_after = editor.session.document().world_matrix(id);
    const auto* moved = editor.session.document().transform_of(id);
    result.movable_pivot = moved && matrix_after && moved->origin != origin_before &&
        matrix_near(*matrix_before, *matrix_after);
    const core::Point moved_origin = moved ? moved->origin : core::Point{};

    if (const auto east = canvas.transform_handle_geometry(3);
        moved && east && send_drag(3, east->center() + local_x * 14.0)) {
      const auto* resized = editor.session.document().transform_of(id);
      result.resize_retains_pivot = resized && resized->origin == moved_origin;
      undo_drag();
    }

    const auto pivot_geometry = canvas.transform_handle_geometry(9);
    const auto rotate_geometry = canvas.transform_handle_geometry(8);
    if (const auto* before_rotation = editor.session.document().transform_of(id);
        pivot_geometry && rotate_geometry && before_rotation) {
      const double rotation_before = before_rotation->rotation;
      const QPointF pivot_point = pivot_geometry->center();
      const QPointF start = rotate_geometry->center();
      const QPointF vector = start - pivot_point;
      constexpr double turn = 22.0 * std::numbers::pi / 180.0;
      const QPointF target = pivot_point + QPointF{
          vector.x() * std::cos(turn) - vector.y() * std::sin(turn),
          vector.x() * std::sin(turn) + vector.y() * std::cos(turn)};
      if (send_drag(8, target)) {
        const auto* rotated = editor.session.document().transform_of(id);
        const auto pivot_after = canvas.transform_handle_geometry(9);
        result.rotation_uses_pivot = rotated && pivot_after &&
            rotated->origin == moved_origin && rotated->rotation != rotation_before &&
            near_point(pivot_point, pivot_after->center());
        undo_drag();
      }
    }
    undo_drag();
  }

  const auto escape_matrix = editor.session.document().world_matrix(id);
  const auto* escape_before = editor.session.document().transform_of(id);
  const auto escape_pivot = canvas.transform_handle_geometry(9);
  if (escape_matrix && escape_before && escape_pivot) {
    const core::Point escape_origin = escape_before->origin;
    const std::size_t history_before_escape = editor.session.undo_size();
    const QPointF start = escape_pivot->center();
    QMouseEvent press(QEvent::MouseButtonPress, start, canvas.mapToGlobal(start.toPoint()),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&canvas, &press);
    const QPointF target = start + QPointF(12.0, -9.0);
    QMouseEvent move(QEvent::MouseMove, target, canvas.mapToGlobal(target.toPoint()),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&canvas, &move);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&canvas, &escape);
    const auto* restored = editor.session.document().transform_of(id);
    const auto restored_matrix = editor.session.document().world_matrix(id);
    result.pivot_escape_restores = restored && restored_matrix &&
        restored->origin == escape_origin && matrix_near(*escape_matrix, *restored_matrix) &&
        editor.session.undo_size() == history_before_escape;
  }

  if (editor.session.undo_size() > history_before_rotation) {
    (void)editor.session.undo();
    canvas.submit_scene();
    canvas.update_overlays();
  }
  return result;
}

}  // namespace vecto::ui::windows
