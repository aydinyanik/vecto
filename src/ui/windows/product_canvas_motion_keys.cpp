#include "product_canvas.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../system_cursor.hpp"
#include <QtWidgets/QApplication>

namespace vecto::ui::windows {
bool ProductCanvas::motion_path_press(QPointF position, Qt::KeyboardModifiers modifiers) {
  if (recording_path_press(position)) return true;
  const auto projection = current_projection();
  const core::MotionPathSample* hit{};
  double distance = 8;
  for (const auto& path : motion_paths_) for (const auto& sample : path->samples) {
    if (!sample.valid || (!sample.timing_dot && sample.keys.empty())) continue;
    const auto view = projection.world_to_view(sample.world);
    const double d = std::hypot(view.x-position.x(),view.y-position.y());
    const bool is_key = !sample.keys.empty(), key_priority = hit && !hit->keys.empty();
    if (d <= 8 && (!hit || (is_key && !key_priority) || (is_key == key_priority && d <= distance))) {
      hit = &sample; distance = d;
    }
  }
  if (!hit) return false;
  // Copy identities before selection/preview callbacks replace the path cache.
  const auto keys = hit->keys; const double frame = hit->frame;
  editor_.motion.end_motion_audition();
  const bool add = modifiers.testFlag(Qt::ShiftModifier), toggle = modifiers.testFlag(Qt::ControlModifier);
  if (keys.empty()) (void)editor_.timeline.set_current_frame(static_cast<std::int32_t>(std::round(frame)));
  else if (add || toggle) {
    for (const auto& key : keys) (void)editor_.timeline.select_timeline_key(key,
        toggle ? core::SelectionGesture::toggle : core::SelectionGesture::add);
  } else if (!std::ranges::all_of(keys,[&](const auto& key) {
      return std::ranges::find(editor_.timeline.timeline_selection().keys,key) != editor_.timeline.timeline_selection().keys.end();
    })) (void)editor_.timeline.select_timeline_keys(keys);
  const auto& selection = editor_.timeline.timeline_selection().keys;
  if (!keys.empty() && std::ranges::any_of(keys,[&](const auto& key) {
        return std::ranges::find(selection,key) != selection.end();
      })) {
    MotionKeyDrag drag;
    drag.origin = position; drag.session = editor_.session.document_session_generation();
    drag.revision = editor_.session.document().mutation_revision(); drag.artboard = editor_.session.active_artboard_id();
    drag.owners = editor_.session.selection().ordered; drag.selection = selection;
    if (!add && !toggle) drag.click_selection = keys;
    for (const auto& ref : selection) {
      const auto* track = editor_.session.document().find_container_animation_track(ref.track);
      if (track && track->enabled && (track->property == core::kTransformPositionX || track->property == core::kTransformPositionY) &&
          std::ranges::find(drag.owners,track->owner) != drag.owners.end() &&
          core::animation_component_editable(editor_.session.document(),{track->owner,track->property})) drag.targets.push_back(ref);
    }
    if (std::ranges::any_of(keys,[&](const auto& key) {
          return std::ranges::find(drag.targets,key) != drag.targets.end();
        })) {
      const auto origin = projection.view_to_world({position.x(),position.y()});
      const auto x = projection.view_to_world({position.x()+1,position.y()});
      const auto y = projection.view_to_world({position.x(),position.y()+1});
      drag.world_x = {x.x-origin.x,x.y-origin.y}; drag.world_y = {y.x-origin.x,y.y-origin.y};
      motion_key_drag_ = std::move(drag); grabMouse();
    } else if (!add && !toggle) (void)editor_.timeline.select_timeline_keys(keys);
  }
  status_changed_(QStringLiteral("Frame %1 · %2").arg(frame,0,'g',12).arg(keys.empty()
      ? QStringLiteral("Timing dot") : motion_key_drag_ ? QStringLiteral("Position keys · drag to offset X/Y")
      : QStringLiteral("Dependency keys")));
  submit_scene(); changed_(); return true;
}

bool ProductCanvas::motion_key_context_valid() const {
  const auto& drag = *motion_key_drag_;
  return drag.session == editor_.session.document_session_generation() && drag.artboard == editor_.session.active_artboard_id() &&
      drag.owners == editor_.session.selection().ordered && drag.selection == editor_.timeline.timeline_selection().keys &&
      drag.revision == editor_.session.document().mutation_revision() && (!drag.active || editor_.session.transaction_active());
}

void ProductCanvas::move_motion_keys(QPointF point) {
  if (!motion_key_context_valid()) { cancel_motion_keys(); return; }
  auto& drag = *motion_key_drag_;
  if (!drag.active) {
    if (QLineF(drag.origin,point).length() < QApplication::startDragDistance()) return;
    const auto result = editor_.timeline.begin_key_transaction("Move Position Keys",drag.targets);
    if (!result.ok) { cancel_motion_keys(); failed_(QString::fromStdString(result.message)); return; }
    drag.active = true;
    for (const auto& owner : drag.owners) {
      const auto input = core::MotionPathCache::input(editor_.session.document(),owner);
      if (const auto range = core::MotionPathCache::range_for(input,editor_.timeline.current_frame(),editor_.motion.motion_path_range()))
        drag.ranges.push_back({owner,*range});
    }
    motion_key_updates_.begin_gesture(); setCursor(system_cursor(Qt::ClosedHandCursor));
  }
  motion_key_updates_.offer(point);
}

void ProductCanvas::apply_motion_key_sample(QPointF point) {
  if (!motion_key_drag_ || !motion_key_context_valid()) { cancel_motion_keys(); return; }
  const auto delta = point-motion_key_drag_->origin;
  const auto x = motion_key_drag_->world_x, y = motion_key_drag_->world_y;
  const auto result = editor_.motion.stream_position_key_offset({delta.x()*x.x+delta.y()*y.x,delta.x()*x.y+delta.y()*y.y});
  if (!result.ok) { cancel_motion_keys(); failed_(QString::fromStdString(result.message)); return; }
  motion_key_drag_->revision = editor_.session.document().mutation_revision();
  submit_scene(); changed_();
}

void ProductCanvas::finish_motion_keys(QPointF point) {
  move_motion_keys(point);
  if (!motion_key_drag_) return;
  if (motion_key_drag_->active) motion_key_updates_.flush(point);
  if (!motion_key_drag_) return;
  const bool active = motion_key_drag_->active;
  const auto clicked = motion_key_drag_->click_selection;
  motion_key_updates_.discard(); motion_key_drag_.reset();
  if (mouseGrabber() == this) releaseMouse();
  if (active) {
    const auto result = editor_.session.commit_transaction();
    if (!result.ok) failed_(QString::fromStdString(result.message));
  } else if (!clicked.empty()) (void)editor_.timeline.select_timeline_keys(clicked);
  motion_path_capture_frame_.reset(); unsetCursor(); submit_scene(); changed_();
}

void ProductCanvas::cancel_motion_keys(bool notify) {
  motion_key_updates_.discard();
  if (!motion_key_drag_) return;
  const auto drag = std::move(*motion_key_drag_); motion_key_drag_.reset();
  if (mouseGrabber() == this) releaseMouse();
  if (drag.active && drag.session == editor_.session.document_session_generation() && editor_.session.transaction_active())
    (void)editor_.session.cancel_transaction();
  motion_path_capture_frame_.reset(); unsetCursor();
  if (notify) { submit_scene(); changed_(); }
}
} // namespace vecto::ui::windows
