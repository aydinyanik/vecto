#include "selection_transform_gesture.hpp"
#include "product_canvas.hpp"
#include "hotkey_preferences.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include <cmath>
#include <numbers>

namespace vecto::ui::windows {
bool SelectionTransformGesture::multiple() const {
  return canvas_.editor_.session.selection().ordered.size() > 1;
}

bool SelectionTransformGesture::begin(TransformHandle handle, QPointF point, bool shortcut) {
  auto& c = canvas_;
  if ((!multiple() && !shortcut) || handle > TransformHandle::rotate) return false;
  if (c.editor_.session.transaction_active() || c.refuse_pinned_transform()) return true;
  if (const auto refusal = c.layer_handle_refusal(handle); !refusal.isEmpty()) {
    c.status_changed_(refusal);
    return true;
  }
  auto result = plan_.capture(c.editor_.session.displayed_document(), c.editor_.frame.scene(),
                              c.editor_.session.selection().ordered);
  if (!result.ok) { c.status_changed_(QString::fromStdString(result.message)); return true; }
  rotating_ = handle == TransformHandle::rotate;
  shape_ = c.editor_.tools.canvas_resize_mode() == core::CanvasResizeMode::shape;
  curve_ = false;
  if (shortcut && shape_ && !rotating_ && !multiple() && c.editor_.session.selection().primary)
    if (const auto* path = c.editor_.session.displayed_document().find_path(*c.editor_.session.selection().primary)) {
      curve_ = true; curve_pivot_ = path->transform.origin;
    }
  // Check eligibility before taking pointer capture or creating history.
  std::vector<core::TargetPropertyEdits> edits;
  if (!curve_) result = plan_.sample({1, 1}, plan_.pivot(), shape_, 0., rotating_, edits);
  if (!result.ok) { c.status_changed_(QString::fromStdString(result.message)); return true; }
  result = c.editor_.session.begin_transaction(rotating_ ? "Rotate Selection" : "Resize Selection");
  if (!result.ok) return true;
  c.editor_.tools.hold_children_for_gesture();
  active_ = true; shortcut_ = shortcut; start_ = point;
  factors_ = {1, 1}; degrees_ = 0;
  rotation_radians_ = 0;
  rotation_pointer_angle_.reset();
  c.active_handle_ = handle;
  c.handle_start_projection_ = c.current_projection();
  c.handle_last_view_ = point;
  c.gesture_updates_.begin_gesture();
  c.grabMouse();
  c.setCursor(system_cursor(c.cursor_for_handle(handle)));
  return true;
}

bool SelectionTransformGesture::sample(QPointF point) {
  if (!active_) return false;
  auto& c = canvas_;
  const auto bounds = plan_.bounds();
  anchor_ = plan_.pivot(); factors_ = {1, 1}; degrees_ = 0;
  const auto start = c.handle_start_projection_.view_to_world({start_.x(), start_.y()});
  const auto now = c.handle_start_projection_.view_to_world({point.x(), point.y()});
  if (shortcut_) {
    const auto delta = point - start_;
    const double amount = delta.x() - delta.y();
    if (rotating_) degrees_ = amount * .5;
    else factors_ = {std::exp(std::clamp(amount / 200., -10., 10.)),
                     std::exp(std::clamp(amount / 200., -10., 10.))};
  } else if (rotating_) {
    // Unwrap each step so circling the pivot keeps adding turns instead of
    // folding back to the nearest equivalent angle.
    const double angle = std::atan2(now.y-anchor_.y, now.x-anchor_.x);
    if (!rotation_pointer_angle_)
      rotation_pointer_angle_ = std::atan2(start.y-anchor_.y, start.x-anchor_.x);
    rotation_radians_ += std::remainder(angle - *rotation_pointer_angle_, 2. * std::numbers::pi);
    rotation_pointer_angle_ = angle;
    degrees_ = rotation_radians_ * 180. / std::numbers::pi;
  } else {
    const auto handle = *c.active_handle_;
    const bool west = handle == TransformHandle::north_west || handle == TransformHandle::west || handle == TransformHandle::south_west;
    const bool east = handle == TransformHandle::north_east || handle == TransformHandle::east || handle == TransformHandle::south_east;
    const bool north = handle == TransformHandle::north_west || handle == TransformHandle::north || handle == TransformHandle::north_east;
    const bool south = handle == TransformHandle::south_west || handle == TransformHandle::south || handle == TransformHandle::south_east;
    const bool centered = c.handle_modifiers_.testFlag(Qt::AltModifier);
    anchor_ = {bounds.x + bounds.width * .5, bounds.y + bounds.height * .5};
    if (!centered) {
      if (west || east) anchor_.x = bounds.x + (west ? bounds.width : 0.);
      if (north || south) anchor_.y = bounds.y + (north ? bounds.height : 0.);
    }
    const double multiplier = centered ? 2. : 1.;
    if (west || east) factors_.x = std::max(.01, 1. + (now.x-start.x) * (west ? -1 : 1) * multiplier / std::max(bounds.width, 1e-9));
    if (north || south) factors_.y = std::max(.01, 1. + (now.y-start.y) * (north ? -1 : 1) * multiplier / std::max(bounds.height, 1e-9));
    if (c.handle_modifiers_.testFlag(Qt::ShiftModifier)) {
      const double factor = std::abs(factors_.x-1) >= std::abs(factors_.y-1) ? factors_.x : factors_.y;
      factors_ = {factor, factor};
    }
  }
  if (rotating_ && c.handle_modifiers_.testFlag(Qt::ShiftModifier)) degrees_ = std::round(degrees_ / 15.) * 15.;
  std::vector<core::TargetPropertyEdits> edits;
  auto result = curve_ ? c.editor_.paths.stream_resize_path(factors_, curve_pivot_)
                       : plan_.sample(factors_, anchor_, shape_, degrees_, rotating_, edits);
  if (result.ok && !curve_) result = c.editor_.properties.stream_target_properties(edits);
  if (!result.ok) { c.status_changed_(QString::fromStdString(result.message)); return true; }
  c.submit_scene_and_overlays();
  return true;
}

std::optional<std::array<core::Point, 4>> SelectionTransformGesture::quad() const {
  if (!active_ || !multiple()) return std::nullopt;
  const auto b = plan_.bounds();
  std::array<core::Point, 4> points{{{b.x,b.y}, {b.x+b.width,b.y}, {b.x+b.width,b.y+b.height}, {b.x,b.y+b.height}}};
  const double angle = degrees_ * std::numbers::pi / 180.;
  for (auto& p : points) {
    const auto x = (p.x-anchor_.x)*factors_.x, y = (p.y-anchor_.y)*factors_.y;
    p = {anchor_.x + x*std::cos(angle)-y*std::sin(angle), anchor_.y + x*std::sin(angle)+y*std::cos(angle)};
  }
  return points;
}

void SelectionTransformGesture::clear_drag() {
  active_ = false; shortcut_ = false;
  if (!mode_ && cursor_) { canvas_.setCursor(system_cursor(*cursor_)); cursor_.reset(); }
}

void SelectionTransformGesture::cancel() {
  if (!mode_ && !active_ && !cursor_) return;
  mode_.reset(); held_ = false; spatial_ = false;
  if (canvas_.spatial_gizmo_held_) {
    canvas_.spatial_gizmo_held_.reset();
    canvas_.submit_scene_and_overlays();
  }
  if (active_) canvas_.cancel_handle_drag();
  // A 3D Rotate or Scale drag of this mode is restored with it.
  if (canvas_.spatial_move_drag_) canvas_.end_spatial_viewport_gesture({}, true);
  clear_drag();
  canvas_.releaseMouse();
}

void SelectionTransformGesture::resume_cursor() {
  if (mode_) canvas_.setCursor(system_cursor(canvas_.cursor_for_handle(*mode_)));
}

bool SelectionTransformGesture::key(QKeyEvent* event) {
  auto& c = canvas_;
  if (event->key() == Qt::Key_Escape && (mode_ || active_)) {
    if (event->type() == QEvent::KeyPress) cancel();
    event->accept(); return true;
  }
  if (event->type() == QEvent::KeyRelease) {
    if (!held_ || event->key() != key_) return false;
    if (!event->isAutoRepeat() && spatial_) {
      // 3D: a held key was a temporary drag; a tap shows that key's gizmo instead of staying active.
      const auto gizmo = mode_ == TransformHandle::rotate ? core::SpatialGizmoMode::rotate : core::SpatialGizmoMode::scale;
      held_ = false; spatial_ = false;
      mode_.reset();
      if (!active_) clear_drag();
      if (used_) {
        c.spatial_gizmo_held_.reset();
        c.submit_scene_and_overlays();
      } else {
        c.activate_move_tool(false);
        c.set_spatial_gizmo(gizmo);
      }
    } else if (!event->isAutoRepeat()) {
      held_ = false; if (used_) { mode_.reset(); if (!active_) clear_drag(); }
    }
    event->accept(); return true;
  }
  if (c.editor_.session.text_edit() || c.camera_navigation_mode_ != CameraNavigationMode::edit) return false;
  const bool scale = hotkeys().matches("ScaleTool", *event);
  const bool rotate = hotkeys().matches("RotateTool", *event);
  if (!scale && !rotate) return false;
  if (event->type() == QEvent::KeyPress && !event->isAutoRepeat() && !active_ && !c.active_handle_ && !c.dragging_) {
    c.cancel_move_shortcut();
    c.zoom_gesture_.cancel();
    mode_ = rotate ? TransformHandle::rotate : TransformHandle::south_east;
    held_ = true; used_ = false; key_ = event->key();
    if (!cursor_) cursor_ = c.cursor();
    c.setFocus(Qt::ShortcutFocusReason);
    c.setCursor(system_cursor(c.cursor_for_handle(*mode_)));
    // A 3D selection turns about the view axis and scales X, Y and Z together while the key is
    // held, and shows that gizmo meanwhile.
    // Points of a 3D Spline only move: they take no 3D rotate or scale of their own.
    const auto spatial_context = c.spatial_move_context(true);
    spatial_ = spatial_context && spatial_context->points.empty();
    if (spatial_) {
      c.spatial_gizmo_held_ = rotate ? core::SpatialGizmoMode::rotate : core::SpatialGizmoMode::scale;
      c.spatial_move_hover_ = 0;
      c.submit_scene_and_overlays();
    }
    c.status_changed_(spatial_
        ? (rotate ? QStringLiteral("Rotate in 3D: hold R and drag anywhere to turn about the view axis; right/up turns clockwise. Shift snaps to 15°. Tap R for the Rotate gizmo.")
                  : QStringLiteral("Scale in 3D: hold S and drag anywhere; right/up enlarges X, Y and Z together. Tap S for the Scale gizmo."))
        : (rotate ? QStringLiteral("Rotate: drag anywhere; right/up increases the angle. Escape cancels.")
                  : QStringLiteral("Scale: drag anywhere; right/up enlarges using the active Shape/Transform mode. Escape cancels.")));
  }
  event->accept(); return true;
}

bool SelectionTransformGesture::pointer(QMouseEvent* event) {
  auto& c = canvas_;
  // A 3D Rotate or Scale drag of this mode runs as the canvas's spatial gizmo gesture.
  if (c.spatial_move_drag_) return false;
  if ((!mode_ && !shortcut_) || c.panning_) return false;
  if (!active_ && event->type() != QEvent::MouseMove && event->button() != Qt::LeftButton) return false;
  if (vecto::ui::TabletInput::parked_pointer(*event)) return true;
  c.pointer_view_ = event->position(); c.handle_modifiers_ = event->modifiers();
  if (event->type() == QEvent::MouseButtonPress && event->button() == Qt::LeftButton && mode_) {
    used_ = true;
    if (const auto context = c.spatial_move_context(true);
        !c.editor_.session.transaction_active() && context && context->points.empty()) {
      // A 3D selection: Scale changes X, Y and Z together; Rotate turns about the view axis.
      (void)c.begin_spatial_move(event->position(), *mode_ == TransformHandle::rotate
          ? core::kSpatialRotateShortcut : core::kSpatialScaleShortcut, event->modifiers());
      event->accept(); return true;
    }
    begin(*mode_, event->position(), true);
  } else if (event->type() == QEvent::MouseMove && active_) {
    c.gesture_updates_.offer(event->position());
  } else if (event->type() == QEvent::MouseButtonRelease && event->button() == Qt::LeftButton && active_) {
    c.finish_handle_drag(event->position()); c.releaseMouse();
  }
  event->accept(); return true;
}

void SelectionTransformGesture::event(QEvent* event) {
  if ((mode_ || active_) && (event->type() == QEvent::Hide || event->type() == QEvent::WindowDeactivate ||
      event->type() == QEvent::FocusOut || (event->type() == QEvent::UngrabMouse && active_))) cancel();
}
} // namespace vecto::ui::windows
