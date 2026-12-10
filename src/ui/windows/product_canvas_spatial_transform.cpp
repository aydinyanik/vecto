// 3D Rotate and Scale drags of the spatial transform gizmo and the R/S shortcut gestures.
#include "vecto/core/camera_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "product_canvas.hpp"
#include "solved_camera_field.hpp"
#include "hotkey_preferences.hpp"
#include <QtWidgets/QApplication>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::ui::windows {
void ProductCanvas::update_spatial_transform_drag(QPointF pointer) {
  auto& drag = *spatial_move_drag_;
  const bool rotating = core::spatial_rotate_handle(drag.handle);
  const auto origin = drag.layout.origin;
  // The rotation in degrees: pointer travel for the shortcut, the unwrapped pointer angle
  // around the gizmo center for a ring.
  const auto rotation_degrees = [&] {
    if (drag.handle == core::kSpatialRotateShortcut) {
      // Right/up adds rotation, as the 2D Rotate shortcut.
      const auto delta = pointer - drag.pointer;
      return (delta.x() - delta.y()) * .5;
    }
    const double angle = std::atan2(pointer.y() - origin.y, pointer.x() - origin.x);
    if (!drag.pointer_angle)
      drag.pointer_angle = std::atan2(drag.pointer.y() - origin.y, drag.pointer.x() - origin.x);
    // Unwrap each step so circling the center keeps adding turns.
    drag.radians += std::remainder(angle - *drag.pointer_angle, 2 * std::numbers::pi);
    drag.pointer_angle = angle;
    return drag.radians * 180 / std::numbers::pi;
  };
  // The scale factor: pointer travel for the shortcut, distance from the gizmo center for the
  // uniform circle, and travel along the drawn arrow for an axis handle.
  const auto scale_factor = [&] {
    const core::Point now{pointer.x() - origin.x, pointer.y() - origin.y};
    const core::Point first{drag.pointer.x() - origin.x, drag.pointer.y() - origin.y};
    if (drag.handle == core::kSpatialScaleShortcut) {
      // Right/up enlarges, as the 2D Scale shortcut.
      const auto delta = pointer - drag.pointer;
      return std::exp(std::clamp((delta.x() - delta.y()) / 200., -10., 10.));
    }
    if (drag.handle == core::kSpatialScaleUniform || drag.handle >= core::kSpatialScalePlane)
      return std::hypot(now.x, now.y) / std::max(1., std::hypot(first.x, first.y));
    const auto end = drag.layout.axes[drag.handle - core::kSpatialScaleAxis];
    const core::Point axis{end.x - origin.x, end.y - origin.y};
    const double length = std::max(1., std::hypot(axis.x, axis.y));
    const core::Point direction{axis.x / length, axis.y / length};
    const double from = first.x * direction.x + first.y * direction.y;
    const double to = now.x * direction.x + now.y * direction.y;
    return std::abs(from) > 4 ? to / from : 1 + (to - from) / length;
  };
  core::SpatialMatrix linear;
  if (rotating) {
    double degrees = rotation_degrees();
    if (QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)) degrees = std::round(degrees / 15.) * 15.;
    linear = core::spatial_axis_rotation(drag.axis, degrees * drag.turn * std::numbers::pi / 180);
  } else {
    const double factor = std::max(.01, scale_factor());
    // Which gizmo axes the handle scales: one axis, a plane (XY, XZ, YZ) or all three.
    std::array<bool, 3> scaled{true, true, true};
    if (drag.handle >= core::kSpatialScaleAxis && drag.handle < core::kSpatialScaleUniform) {
      scaled.fill(false);
      scaled[drag.handle - core::kSpatialScaleAxis] = true;
    } else if (drag.handle >= core::kSpatialScalePlane) {
      constexpr std::array<std::array<bool, 3>, 3> planes{{{true, true, false}, {true, false, true}, {false, true, true}}};
      scaled = planes[drag.handle - core::kSpatialScalePlane];
    }
    // Along the gizmo's axes: F D F^T, which is D itself for the World frame.
    const auto& frame = drag.context.frame;
    for (unsigned row = 0; row < 3; ++row)
      for (unsigned column = 0; column < 3; ++column) {
        double value = 0;
        for (unsigned axis = 0; axis < 3; ++axis) {
          const auto& a = frame[axis];
          const std::array<double, 3> direction{a.x, a.y, a.z};
          value += (scaled[axis] ? factor : 1.) * direction[row] * direction[column];
        }
        linear.m[row * 4 + column] = value;
      }
  }
  if (!drag.started) {
    // A Solved Camera's solved pose is read-only on the canvas as in its fields: the edit skips
    // it; when nothing else is selected it is refused with the fields' explanation.
    const auto roots = editor_.session.document().hierarchy_roots(editor_.session.selection().ordered);
    const auto solved = rotating
        ? solved_transform_refusal(editor_, roots, {core::kTransformPositionX, core::kTransformPositionY,
              "transform.position.z", core::kTransformRotation, "transform.rotation.x", "transform.rotation.y"})
        : solved_transform_refusal(editor_, roots, {core::kTransformPositionX, core::kTransformPositionY,
              "transform.position.z", core::kTransformScaleX, core::kTransformScaleY, "transform.scale.z"});
    if (!solved.isEmpty()) {
      end_spatial_viewport_gesture({}, true);
      status_changed_(solved);
      return;
    }
    if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
    const auto begun = editor_.session.begin_transaction(rotating ? "Rotate in 3D" : "Scale in 3D");
    if (!begun.ok) {
      end_spatial_viewport_gesture({}, true);
      failed_(QString::fromStdString(begun.message));
      return;
    }
    drag.started = true;
  }
  const auto result = editor_.cameras.stream_spatial_transform(drag.context.pivot, linear);
  if (!result.ok) {
    end_spatial_viewport_gesture({}, true);
    failed_(QString::fromStdString(result.message));
    return;
  }
  submit_scene_and_overlays();
  changed_();
}

void ProductCanvas::set_spatial_gizmo(core::SpatialGizmoMode mode) {
  spatial_gizmo_mode_ = mode;
  spatial_gizmo_held_.reset();
  spatial_move_hover_ = 0;
  // The gizmo shows with the transform box of the Move tool.
  if (editor_.tools.widget_mode() != core::CanvasWidgetMode::transform_box)
    editor_.tools.set_canvas_widget_mode(core::CanvasWidgetMode::transform_box);
  status_changed_(mode == core::SpatialGizmoMode::move ? QStringLiteral("Move gizmo. Tap V again to show every gizmo.")
      : mode == core::SpatialGizmoMode::rotate ? QStringLiteral("Rotate gizmo. Hold R and drag anywhere to turn about the view axis.")
      : mode == core::SpatialGizmoMode::scale ? QStringLiteral("Scale gizmo. Hold S and drag anywhere to scale X, Y and Z together.")
      : QStringLiteral("Move, rotate and scale gizmo. Tap V for the Move gizmo only."));
  submit_scene_and_overlays();
  changed_();
}

void ProductCanvas::toggle_spatial_gizmo_space() {
  spatial_gizmo_local_ = !spatial_gizmo_local_;
  spatial_move_hover_ = 0;
  const auto key = hotkeys().binding(QStringLiteral("SpatialGizmoSpace")).text();
  status_changed_(spatial_gizmo_local_
      ? QStringLiteral("Local gizmo axes: the handles follow the active object's own X, Y and Z. %1 returns to World.").arg(key)
      : QStringLiteral("World gizmo axes: the handles follow the artboard's X, Y and Z. %1 switches to Local.").arg(key));
  submit_scene_and_overlays();
  changed_();
}
} // namespace vecto::ui::windows
