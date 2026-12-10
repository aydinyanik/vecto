#include "product_canvas.hpp"
#include "vecto/core/spline_3d.hpp"
#include "attribute_tooltips.hpp"
#include "tracking_marker_menu.hpp"
#include "tracking_scene_canvas.hpp"
#include "tracking_solve_residuals.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/primitive_frame.hpp"
#include "vecto/core/primitive_paths.hpp"

#include <cmath>
#include <unordered_set>

namespace vecto::ui::windows {

bool ProductCanvas::handle_pen_press(
    QPointF view, Qt::KeyboardModifiers modifiers) {
  const auto component = hit_path_component(view);
  if (component && component->component == core::PathComponent::anchor &&
      modifiers.testFlag(Qt::ControlModifier) && delete_pen_anchor_at(view)) return true;
  // Control-drag from empty canvas toggles the selected Curve's points, as in the Node tool.
  if (!component && modifiers.testFlag(Qt::ControlModifier) && !editor_.paths.pen_session() &&
      editor_.session.selection().primary &&
      core::find_curve(editor_.session.document(), *editor_.session.selection().primary)) {
    pen_hover_view_.reset();
    path_marquee_press_ = PathMarqueePress{std::nullopt, std::nullopt, modifiers};
    marquee_start_ = marquee_end_ = view;
    grabMouse();
    return true;
  }
  if (component && component->component == core::PathComponent::anchor &&
      modifiers.testFlag(Qt::AltModifier) && begin_path_component_drag(view, modifiers)) return true;
  if (component && pen_should_edit_component(*component) &&
      begin_path_component_drag(view)) return true;
  begin_pen_gesture(view);
  grabMouse();
  return true;
}

void ProductCanvas::begin_pen_gesture(QPointF view) {
  pen_gesture_active_ = true;
  active_snap_.reset();
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  pen_hover_view_.reset();
  pen_close_press_ = false;
  pen_continue_press_ = false;
  pen_insert_press_.reset();
  pen_press_view_ = pen_drag_view_ = view;
  const auto projection = current_projection();
  const auto near_view = [&](core::Point world) {
    const auto point = projection.world_to_view(world);
    return std::hypot(point.x - view.x(), point.y - view.y()) <= 8.0;
  };
  if (editor_.paths.pen_session()) {
    const auto& session = *editor_.paths.pen_session();
    const auto* path = core::find_curve(editor_.session.document(), session.owner);
    const auto world = path ? editor_.session.document().world_matrix(path->id)
                            : std::optional<core::AffineTransform>{};
    const auto contour = path ? std::ranges::find(path->contours, session.contour,
                                                   &core::PathContourIntent::id)
                              : std::vector<core::PathContourIntent>::const_iterator{};
    const auto* closure = path && contour != path->contours.end() && !contour->anchors.empty()
        ? &(session.prepend ? contour->anchors.back() : contour->anchors.front()) : nullptr;
    if (path && world && closure && contour->anchors.size() >= 2 &&
        near_view(map_parameter_point_to_world(path->id, closure->position).value_or(core::Point{}))) {
      pen_close_press_ = true;
    }
    return;
  }
  if (!editor_.session.selection().primary) return;
  const auto* path = core::find_curve(editor_.session.document(), *editor_.session.selection().primary);
  const auto world = path ? editor_.session.document().world_matrix(path->id)
                          : std::optional<core::AffineTransform>{};
  if (!path || !world) return;
  for (const auto& contour : path->contours) {
    if (contour.closed || contour.anchors.empty()) continue;
    for (const auto& endpoint : {contour.anchors.front(), contour.anchors.back()}) {
      const auto endpoint_world = map_curve_point_to_world(path->id, endpoint.position,
          curve_component_depth(path->id, endpoint.id, core::PathComponent::anchor));
      if (!endpoint_world || !near_view(*endpoint_world)) continue;
      const auto result = editor_.paths.continue_pen_path(path->id, contour.id, endpoint.id);
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else pen_continue_press_ = true;
      return;
    }
  }
  const auto local_transform = core::inverse(*world);
  if (!local_transform) return;
  const auto nearest = nearest_curve_segment(*path, view);
  if (!nearest || nearest->location.parameter <= 1.0e-6 || nearest->location.parameter >= 1.0 - 1.0e-6)
    return;
  if (!near_view(nearest->world)) return;
  pen_insert_press_ = nearest->location;
  pen_insert_owner_ = path->id;
}

void ProductCanvas::update_pen_snap(
    QPointF view, Qt::KeyboardModifiers modifiers) {
  const auto projection = current_projection();
  core::SnapQuery query;
  query.moving_world = projection.view_to_world({view.x(), view.y()});
  query.world_to_view_scale = projection.scale;
  query.toolkit_scale = devicePixelRatioF();
  query.grid_size = snap_preferences_.grid_size;
  query.enabled_classes = snap_preferences_.enabled
      ? core::enabled_snap_classes(snap_preferences_) : 0;
  if (editor_.paths.pen_session()) {
    const auto& session = *editor_.paths.pen_session();
    query.excluded_sources = {session.owner};
    const auto* path = core::find_curve(editor_.session.document(), session.owner);
    const auto world = path ? editor_.session.document().world_matrix(path->id) : std::nullopt;
    const auto contour = path ? std::ranges::find(path->contours, session.contour,
        &core::PathContourIntent::id) : std::vector<core::PathContourIntent>::const_iterator{};
    const auto endpoint = path && contour != path->contours.end()
        ? std::ranges::find(contour->anchors, session.endpoint,
                            &core::PathAnchorIntent::id)
        : std::vector<core::PathAnchorIntent>::const_iterator{};
    const bool orthogonal = modifiers.testFlag(Qt::ShiftModifier) &&
        (!snap_preferences_.enabled || snap_preferences_.orthogonal);
    const bool angular = modifiers.testFlag(Qt::ControlModifier) ||
        (snap_preferences_.enabled && snap_preferences_.angles);
    if (world && contour != path->contours.end() && endpoint != contour->anchors.end() &&
        (orthogonal || angular)) {
      query.gesture_origin_world = map_parameter_point_to_world(path->id, endpoint->position);
      query.angle_constraint = orthogonal ? core::AngleConstraint::degrees_90
                                          : core::AngleConstraint::configured;
      query.angle_increment_degrees = snap_preferences_.angle_increment_degrees;
      query.enabled_classes = 0;
    }
  }
  active_snap_ = query.enabled_classes != 0 ||
          query.angle_constraint != core::AngleConstraint::none
      ? perspective_snap(query) : std::nullopt;
}

void ProductCanvas::update_pen_gesture(QPointF view) {
  pen_drag_view_ = view;
  update_pen_snap(pen_press_view_, QGuiApplication::keyboardModifiers());
  if (pen_insert_press_ &&
      (pen_drag_view_ - pen_press_view_).manhattanLength() >= 3.0 &&
      begin_path_segment_drag(pen_press_view_)) {
    pen_gesture_active_ = false;
    pen_insert_press_.reset();
    update_path_segment_drag(view);
  } else {
    submit_scene();
  }
}

void ProductCanvas::finish_pen_gesture(
    QPointF view, Qt::KeyboardModifiers modifiers) {
  pen_gesture_active_ = false;
  pen_hover_view_.reset();
  pen_drag_view_ = view;
  if (pen_close_press_) {
    pen_close_press_ = false;
    const auto result = editor_.paths.close_pen_path();
    if (!result.ok) failed_(QString::fromStdString(result.message));
    submit_scene_and_overlays(); changed_();
    return;
  }
  if (pen_continue_press_) {
    pen_continue_press_ = false;
    submit_scene_and_overlays(); changed_();
    return;
  }
  if (pen_insert_press_) {
    const auto insertion = *pen_insert_press_;
    pen_insert_press_.reset();
    const auto result = editor_.paths.insert_path_anchor(
        pen_insert_owner_, insertion.contour, insertion.segment, insertion.parameter);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    submit_scene_and_overlays(); changed_();
    return;
  }
  const auto projection = current_projection();
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  core::Point anchor_world = projection.view_to_world(
      {pen_press_view_.x(), pen_press_view_.y()});
  core::SnapQuery anchor_query;
  anchor_query.moving_world = anchor_world;
  anchor_query.world_to_view_scale = projection.scale;
  anchor_query.toolkit_scale = devicePixelRatioF();
  anchor_query.grid_size = snap_preferences_.grid_size;
  anchor_query.enabled_classes = snap_preferences_.enabled
      ? core::enabled_snap_classes(snap_preferences_) : 0;
  if (editor_.paths.pen_session()) {
    const auto& session = *editor_.paths.pen_session();
    anchor_query.excluded_sources = {session.owner};
    const auto* path = core::find_curve(editor_.session.document(), session.owner);
    const auto world = path ? editor_.session.document().world_matrix(path->id) : std::nullopt;
    const auto contour = path ? std::ranges::find(path->contours, session.contour,
        &core::PathContourIntent::id) : std::vector<core::PathContourIntent>::const_iterator{};
    const auto endpoint = path && contour != path->contours.end()
        ? std::ranges::find(contour->anchors, session.endpoint,
                            &core::PathAnchorIntent::id)
        : std::vector<core::PathAnchorIntent>::const_iterator{};
    const bool orthogonal = modifiers.testFlag(Qt::ShiftModifier) &&
        (!snap_preferences_.enabled || snap_preferences_.orthogonal);
    const bool angular = modifiers.testFlag(Qt::ControlModifier) ||
        (snap_preferences_.enabled && snap_preferences_.angles);
    if (world && contour != path->contours.end() && endpoint != contour->anchors.end() &&
        (orthogonal || angular)) {
      anchor_query.gesture_origin_world = map_parameter_point_to_world(path->id, endpoint->position);
      anchor_query.angle_constraint = orthogonal ? core::AngleConstraint::degrees_90
                                                 : core::AngleConstraint::configured;
      anchor_query.angle_increment_degrees = snap_preferences_.angle_increment_degrees;
      anchor_query.enabled_classes = 0;
    }
  }
  active_snap_ = perspective_snap(anchor_query);
  if (active_snap_) anchor_world = active_snap_->snapped_world;

  // A click-drag authors tangent length/direction. Shift is intentionally reserved
  // for the segment endpoint and does not constrain existing or newly drawn handles.
  std::optional<core::Point> drag_world;
  if ((view - pen_press_view_).manhattanLength() >= 3.0) {
    drag_world = projection.view_to_world({view.x(), view.y()});
    if (modifiers.testFlag(Qt::ControlModifier) ||
        (snap_preferences_.enabled && snap_preferences_.angles)) {
      core::SnapQuery handle_query;
      handle_query.moving_world = *drag_world;
      handle_query.gesture_origin_world = anchor_world;
      handle_query.angle_constraint = core::AngleConstraint::configured;
      handle_query.angle_increment_degrees = snap_preferences_.angle_increment_degrees;
      handle_query.enabled_classes = 0;
      handle_query.world_to_view_scale = projection.scale;
      handle_query.toolkit_scale = devicePixelRatioF();
      if (const auto snapped = perspective_snap(handle_query))
        drag_world = snapped->snapped_world;
    }
  }
  const auto result = editor_.paths.pen_session()
      ? editor_.paths.append_pen_anchor(anchor_world, drag_world)
      : editor_.paths.begin_pen_path(anchor_world, drag_world);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  submit_scene_and_overlays(); changed_();
}

std::optional<ProductCanvas::PathComponentHit> ProductCanvas::hit_path_component(QPointF view) const {
  if ((!node_tool_active_ && !corner_tool_active_ && !pen_tool_active_ &&
       !pencil_tool_active_) || !editor_.session.selection().primary)
    return std::nullopt;
  const auto* path = corner_tool_active_ ? corner_edit_path()
                                         : core::find_curve(editor_.session.displayed_document(), 
                                               *editor_.session.selection().primary);
  const auto world_matrix = path ? editor_.session.displayed_document().world_matrix(path->id)
                                 : std::optional<core::AffineTransform>{};
  if (!path || !world_matrix) return std::nullopt;
  const auto projection = current_projection();
  // A 3D Spline's points are hit where the camera shows them, at their own local Z.
  const auto distance = [&](core::Point local, const core::Uuid& anchor, core::PathComponent component) {
    const auto world = map_curve_point_to_world(path->id, local, curve_component_depth(path->id, anchor, component));
    if (!world) return std::numeric_limits<double>::infinity();
    const auto projected = projection.world_to_view(*world);
    return std::hypot(projected.x - view.x(), projected.y - view.y());
  };
  std::optional<PathComponentHit> best;
  double best_distance = 8.0;
  // Handles of every selected anchor are drawn and grabbable; they win over anchors.
  if (!corner_tool_active_ && !editor_.point_tags.point_tag_editing()) {
    std::unordered_set<core::Uuid> selected;
    for (const auto& component : editor_.session.selected_path_components()) selected.insert(component.anchor);
    if (selected_path_component_) selected.insert(selected_path_component_->anchor);
    for (const auto& contour : path->contours) for (const auto& anchor : contour.anchors) {
      if (!selected.contains(anchor.id)) continue;
      for (const auto side : {core::PathComponent::incoming_handle, core::PathComponent::outgoing_handle}) {
        const double candidate = curve_handle_present(path->id, anchor, side)
            ? distance(curve_handle_end(anchor, side), anchor.id, side)
            : best_distance + 1.0;
        if (candidate <= best_distance) { best_distance = candidate; best = PathComponentHit{contour.id, anchor.id, side}; }
      }
    }
    if (best) return best;
  }
  for (const auto& contour : path->contours) for (const auto& anchor : contour.anchors) {
    const double candidate = distance(anchor.position, anchor.id, core::PathComponent::anchor);
    if (candidate <= best_distance) {
      best_distance = candidate;
      best = PathComponentHit{contour.id, anchor.id, core::PathComponent::anchor};
    }
  }
  return best;
}

bool ProductCanvas::update_path_hover(std::optional<QPointF> view) {
  auto hovered = view && (node_tool_active_ || pen_tool_active_) ? hit_path_component(*view)
                                                                  : std::nullopt;
  if (hovered == hovered_path_component_) return false;
  hovered_path_component_ = hovered;
  return true;
}

bool ProductCanvas::pen_should_edit_component(
    const PathComponentHit& hit) const {
  if (hit.component != core::PathComponent::anchor || !editor_.session.selection().primary)
    return true;
  const auto* path = core::find_curve(editor_.session.document(), *editor_.session.selection().primary);
  if (!path) return false;
  const auto contour = std::ranges::find(path->contours, hit.contour,
                                         &core::PathContourIntent::id);
  if (contour == path->contours.end() || contour->closed || contour->anchors.empty())
    return true;
  return hit.anchor != contour->anchors.front().id &&
      hit.anchor != contour->anchors.back().id;
}

bool ProductCanvas::begin_path_segment_drag(QPointF view) {
  if (editor_.point_tags.point_tag_editing()) return false;
  if (!editor_.session.selection().primary) return false;
  const core::Uuid owner = *editor_.session.selection().primary;
  const auto* path = core::find_curve(editor_.session.displayed_document(), owner);
  const auto world = path ? editor_.session.displayed_document().world_matrix(owner) : std::nullopt;
  const auto local_from_world = world ? core::inverse(*world) : std::nullopt;
  if (!path || !world || !local_from_world) return false;
  const auto projection = current_projection();
  const core::Point pointer_world = projection.view_to_world({view.x(), view.y()});
  // The segment is found where the canvas shows it; a 3D Spline segment bends in
  // the plane parallel to its working plane at the grabbed point's depth.
  const auto hit = nearest_curve_segment(*path, view);
  if (!hit || hit->location.parameter <= 0.02 || hit->location.parameter >= 0.98)
    return false;
  const auto nearest = &hit->location;
  const auto nearest_view = projection.world_to_view(hit->world);
  if (std::hypot(nearest_view.x - view.x(), nearest_view.y - view.y()) > 8.0)
    return false;
  const auto mapped_pointer = unmap_curve_point_from_world(owner, pointer_world, hit->depth);
  if (!mapped_pointer) return false;
  const core::Point pointer_local = *mapped_pointer;
  if (const auto refusal = core::selected_layer_base_write_refusal(editor_.session.document()); !refusal.empty()) {
    status_changed_(QString::fromStdString(refusal));
    return true;
  }
  if (!editor_.session.begin_transaction("Bend Path Segment").ok) return false;
  path_segment_drag_ = PathSegmentDrag{owner, nearest->contour, nearest->segment,
                                       nearest->parameter, pointer_local, view, false, hit->depth};
  grabMouse();
  return true;
}

void ProductCanvas::update_path_segment_drag(QPointF view) {
  if (!path_segment_drag_) return;
  if (!path_segment_drag_->changed &&
      (view - path_segment_drag_->press_view).manhattanLength() < 3.0) return;
  path_segment_drag_->changed = true;
  const auto world = editor_.session.displayed_document().world_matrix(path_segment_drag_->owner);
  const auto local_from_world = world ? core::inverse(*world) : std::nullopt;
  if (!local_from_world) return;
  const auto pointer_world = current_projection().view_to_world({view.x(), view.y()});
  const auto mapped_pointer = unmap_curve_point_from_world(path_segment_drag_->owner, pointer_world,
                                                           path_segment_drag_->depth);
  if (!mapped_pointer) return;
  const auto pointer_local = *mapped_pointer;
  core::Point delta{pointer_local.x - path_segment_drag_->last_local.x,
                    pointer_local.y - path_segment_drag_->last_local.y};
  if (QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)) {
    if (std::abs(delta.x) >= std::abs(delta.y)) delta.y = 0.0;
    else delta.x = 0.0;
  }
  const auto result = editor_.paths.stream_path_segment_bend(
      path_segment_drag_->owner, path_segment_drag_->contour,
      path_segment_drag_->segment, path_segment_drag_->parameter, delta,
      QGuiApplication::keyboardModifiers().testFlag(Qt::AltModifier));
  path_segment_drag_->last_local = pointer_local;
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else { update_overlays(nullptr, false); submit_scene(); }
}

void ProductCanvas::finish_path_segment_drag(QPointF view) {
  update_path_segment_drag(view);
  const bool changed = path_segment_drag_ && path_segment_drag_->changed;
  path_segment_drag_.reset();
  if (editor_.session.transaction_active()) {
    if (changed) (void)editor_.session.commit_transaction();
    else (void)editor_.session.cancel_transaction();
  }
  submit_settled_gesture();
}

void ProductCanvas::cancel_path_segment_drag() {
  path_segment_drag_.reset();
  if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  submit_scene_and_overlays(); changed_();
}

bool ProductCanvas::begin_path_component_drag(QPointF view, Qt::KeyboardModifiers modifiers) {
  const auto hit = hit_path_component(view);
  if (!hit) return false;
  if (editor_.point_tags.point_tag_editing()) {
    if (hit->component != core::PathComponent::anchor) return true;
    const std::array ids{hit->anchor};
    const auto result = editor_.point_tags.edit_point_tag_members(
        modifiers.testFlag(Qt::ControlModifier) ? core::PointMembershipAction::subtract
        : modifiers.testFlag(Qt::ShiftModifier) ? core::PointMembershipAction::add
                                               : core::PointMembershipAction::replace, ids);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    submit_scene_and_overlays(); changed_(); return true;
  }
  selected_path_component_ = *hit;
  const auto owner = *editor_.session.selection().primary;
  const bool pull_out = hit->component == core::PathComponent::anchor && modifiers.testFlag(Qt::AltModifier);
  const auto selection_gesture = pull_out ? core::SelectionGesture::replace
      : modifiers.testFlag(Qt::ControlModifier)
      ? core::SelectionGesture::toggle
      : modifiers.testFlag(Qt::ShiftModifier) ? core::SelectionGesture::add
                                               : core::SelectionGesture::replace;
  const core::PathComponentRef hit_ref{owner, hit->contour, hit->anchor, hit->component};
  // A handle of a selected anchor drags without changing the point selection.
  const bool selected_handle = hit->component != core::PathComponent::anchor &&
      std::ranges::any_of(editor_.session.selected_path_components(), [&](const auto& selected) {
        return selected.owner == owner && selected.anchor == hit->anchor;
      });
  if (!selected_handle && (selection_gesture != core::SelectionGesture::replace ||
      std::ranges::find(editor_.session.selected_path_components(), hit_ref) == editor_.session.selected_path_components().end()))
    (void)editor_.paths.select_path_component(hit_ref, selection_gesture);
  if (!selected_handle && std::ranges::find(editor_.session.selected_path_components(), hit_ref) ==
      editor_.session.selected_path_components().end()) {
    selected_path_component_.reset();
    submit_scene(); changed_();
    return true;
  }
  const auto* path = core::find_curve(editor_.session.displayed_document(), owner);
  const auto world = editor_.session.displayed_document().world_matrix(owner);
  const auto inverse = world ? core::inverse(*world) : std::nullopt;
  if (!path || !inverse) return true;
  const auto contour = std::ranges::find(path->contours, hit->contour,
                                         &core::PathContourIntent::id);
  if (contour == path->contours.end()) return true;
  const auto anchor = std::ranges::find(contour->anchors, hit->anchor,
                                        &core::PathAnchorIntent::id);
  if (anchor == contour->anchors.end()) return true;
  core::Point target = anchor->position;
  if (hit->component == core::PathComponent::incoming_handle && anchor->incoming)
    target = {target.x + anchor->incoming->x, target.y + anchor->incoming->y};
  if (hit->component == core::PathComponent::outgoing_handle && anchor->outgoing)
    target = {target.x + anchor->outgoing->x, target.y + anchor->outgoing->y};
  const auto pointer_world = current_projection().view_to_world({view.x(), view.y()});
  // A 3D Spline point is dragged in the plane parallel to its working plane, at its own local Z.
  path_drag_depth_ = curve_component_depth(owner, hit->anchor, hit->component);
  const auto mapped_pointer = unmap_curve_point_from_world(owner, pointer_world, path_drag_depth_);
  if (!mapped_pointer) return true;
  const auto pointer_local = *mapped_pointer;
  path_drag_offset_ = {target.x - pointer_local.x, target.y - pointer_local.y};
  path_drag_pointer_start_local_ = pointer_local;
  path_drag_starts_.clear();
  for (const auto& selected : editor_.session.selected_path_components()) {
    if (selected.owner != owner || selected.component != core::PathComponent::anchor) continue;
    const auto selected_contour = std::ranges::find(path->contours, selected.contour,
                                                     &core::PathContourIntent::id);
    if (selected_contour == path->contours.end()) continue;
    const auto selected_anchor = std::ranges::find(selected_contour->anchors, selected.anchor,
                                                    &core::PathAnchorIntent::id);
    if (selected_anchor != selected_contour->anchors.end())
      path_drag_starts_.push_back({selected, selected_anchor->position});
  }
  if (hit->component != core::PathComponent::anchor || pull_out) path_drag_starts_.clear();
  path_handle_starts_.clear();
  if (selected_handle) {
    std::unordered_set<core::Uuid> seen;
    for (const auto& selected : editor_.session.selected_path_components()) {
      if (selected.owner != owner || !seen.insert(selected.anchor).second) continue;
      const auto selected_contour = std::ranges::find(path->contours, selected.contour, &core::PathContourIntent::id);
      if (selected_contour == path->contours.end()) continue;
      const auto selected_anchor = std::ranges::find(selected_contour->anchors, selected.anchor, &core::PathAnchorIntent::id);
      if (selected_anchor == selected_contour->anchors.end()) continue;
      const auto& handle = hit->component == core::PathComponent::incoming_handle
          ? selected_anchor->incoming : selected_anchor->outgoing;
      if (handle) path_handle_starts_.push_back({{owner, selected.contour, selected.anchor, hit->component},
                                                 selected_anchor->position, *handle});
    }
    if (path_handle_starts_.size() < 2) path_handle_starts_.clear();
  }
  if (pull_out) {  // The handle tip follows the pointer; Shift constrains it around the point.
    path_drag_offset_ = {};
    path_drag_pointer_start_local_ = anchor->position;
  }
  if (const auto refusal = core::selected_layer_base_write_refusal(editor_.session.document()); !refusal.empty()) {
    status_changed_(QString::fromStdString(refusal));
    return true;
  }
  if (!editor_.session.begin_transaction(pull_out ? "Pull Out Handles" : path_drag_starts_.size() > 1
          ? "Move Path Anchors" : "Move Path Node").ok) return true;
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  active_snap_.reset();
  path_drag_ = *hit;
  if (pull_out) path_drag_->component = core::PathComponent::outgoing_handle;
  if (pull_out) path_pull_out_ = PathPullOut{view};
  grabMouse(); submit_scene(); changed_();
  return true;
}

void ProductCanvas::update_path_component_drag(QPointF view) {
  if (!path_drag_ || !editor_.session.selection().primary) return;
  if (path_pull_out_ && !path_pull_out_->moved) {
    if ((view - path_pull_out_->press).manhattanLength() < 3.0) return;
    path_pull_out_->moved = true;
  }
  const auto owner = *editor_.session.selection().primary;
  const auto world_matrix = editor_.session.displayed_document().world_matrix(owner);
  const auto world_inverse = world_matrix ? core::inverse(*world_matrix) : std::nullopt;
  if (!world_inverse) return;
  const auto projection = current_projection();
  core::Point world = projection.view_to_world({view.x(), view.y()});
  const auto mapped_pointer = unmap_curve_point_from_world(owner, world, path_drag_depth_);
  if (!mapped_pointer) return;
  auto local = *mapped_pointer;
  const bool temporarily_break =
      QGuiApplication::keyboardModifiers().testFlag(Qt::AltModifier);
  local.x += path_drag_offset_.x;
  local.y += path_drag_offset_.y;
  const core::Point start{path_drag_pointer_start_local_.x + path_drag_offset_.x,
                          path_drag_pointer_start_local_.y + path_drag_offset_.y};
  world = snap_handle_world(map_curve_point_to_world(owner, local, path_drag_depth_).value_or(world),
      QGuiApplication::keyboardModifiers(), owner,
      map_curve_point_to_world(owner, start, path_drag_depth_));
  const auto snapped_local = unmap_curve_point_from_world(owner, world, path_drag_depth_);
  if (!snapped_local) return;
  local = *snapped_local;
  core::ActionResult result;
  if (!path_handle_starts_.empty()) {
    // Ctrl applies the dragged handle's rotation and scale to the same-side handles of all selected anchors.
    const bool together = QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier);
    const auto dragged = std::ranges::find(path_handle_starts_, path_drag_->anchor,
                                           [](const auto& start) { return start.target.anchor; });
    const core::Point to{local.x - dragged->anchor.x, local.y - dragged->anchor.y};
    const double from_length = std::hypot(dragged->handle.x, dragged->handle.y);
    const double turn = std::atan2(to.y, to.x) - std::atan2(dragged->handle.y, dragged->handle.x);
    const double factor = from_length > 1.0e-9 ? std::hypot(to.x, to.y) / from_length : 1.0;
    std::vector<core::PathComponentMove> moves;
    for (const auto& start : path_handle_starts_) {
      auto handle = start.handle;
      if (&start == &*dragged) handle = to;
      else if (together)
        handle = {factor * (handle.x * std::cos(turn) - handle.y * std::sin(turn)),
                  factor * (handle.x * std::sin(turn) + handle.y * std::cos(turn))};
      moves.push_back({start.target, {start.anchor.x + handle.x, start.anchor.y + handle.y}});
    }
    result = editor_.paths.stream_path_components(moves, temporarily_break);
  } else if (!path_drag_starts_.empty()) {
    const core::Point delta{local.x - start.x, local.y - start.y};
    std::vector<core::PathComponentMove> moves = path_drag_starts_;
    for (auto& move : moves) {
      move.local_position.x += delta.x;
      move.local_position.y += delta.y;
    }
    result = editor_.paths.stream_path_components(moves, temporarily_break);
  } else {
    result = editor_.paths.stream_path_component(
        owner, path_drag_->contour, path_drag_->anchor, path_drag_->component, local,
        temporarily_break, path_pull_out_.has_value());
  }
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else { update_overlays(nullptr, false); submit_scene(); }
}

void ProductCanvas::finish_path_component_drag(QPointF view) {
  update_path_component_drag(view);
  const bool unchanged = path_pull_out_ && !path_pull_out_->moved;
  path_drag_.reset();
  path_pull_out_.reset();
  path_handle_starts_.clear();
  path_drag_starts_.clear();
  active_snap_.reset();
  if (editor_.session.transaction_active())
    (void)(unchanged ? editor_.session.cancel_transaction() : editor_.session.commit_transaction());
  submit_settled_gesture();
}

void ProductCanvas::cancel_path_component_drag() {
  path_drag_.reset();
  path_pull_out_.reset();
  path_handle_starts_.clear();
  path_drag_starts_.clear();
  active_snap_.reset();
  if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  submit_scene_and_overlays(); changed_();
}

void ProductCanvas::apply_path_node_action(core::PathNodeAction action) {
  if (!editor_.session.primary_path_component()) return;
  complete_point_command(editor_.paths.edit_selected_path_nodes(action));
}

void ProductCanvas::complete_point_command(const core::ActionResult& result) {
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return;
  }
  const auto& primary = editor_.session.primary_path_component();
  if (primary) selected_path_component_ = PathComponentHit{primary->contour, primary->anchor, primary->component};
  else selected_path_component_.reset();
  submit_settled_gesture();
}

bool ProductCanvas::delete_pen_anchor_at(QPointF view) {
  const auto hit = hit_path_component(view);
  if (!hit || hit->component != core::PathComponent::anchor ||
      !editor_.session.selection().primary) return false;
  const auto result = editor_.paths.edit_path_node(*editor_.session.selection().primary,
      hit->contour, hit->anchor, core::PathNodeAction::delete_selected);
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return true;
  }
  selected_path_component_.reset();
  pen_hover_view_.reset();
  submit_scene_and_overlays(); changed_();
  return true;
}

bool ProductCanvas::delete_selected_node() {
  if (editor_.point_tags.point_tag_editing()) return true;
  if (delete_selected_splat_points()) return true;
  if (stroke_width_tool_active_) {
    (void)delete_selected_stroke_width_knot();
    return true;
  }
  if (corner_tool_active_ && primitive_corner_preview_ &&
      !primitive_corner_preview_->selected.empty()) return true;
  if (corner_tool_active_ && editor_.session.primary_path_component()) {
    const auto result = editor_.paths.remove_selected_live_corners();
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else { submit_scene_and_overlays(); changed_(); }
    return true;
  }
  if (node_tool_active_ && editor_.session.primary_path_component()) {
    apply_path_node_action(core::PathNodeAction::delete_selected);
    return true;
  }
  if (pen_tool_active_ && editor_.session.primary_path_component()) {
    const auto selected = *editor_.session.primary_path_component();
    const auto result = editor_.paths.edit_path_node(selected.owner, selected.contour,
        selected.anchor, core::PathNodeAction::delete_selected);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else { submit_scene_and_overlays(); changed_(); }
    return true;
  }
  return false;
}

void ProductCanvas::finish_curve_command(const core::ActionResult& result) {
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
  selected_path_component_.reset();
  activate_node_tool(); submit_scene_and_overlays(); changed_();
}

void ProductCanvas::convert_selection_to_curves() {
  finish_curve_command(editor_.paths.convert_selection_to_curves());
}

void ProductCanvas::convert_selection_glyphs_to_curves() {
  finish_curve_command(editor_.paths.convert_selection_glyphs_to_curves());
}

void ProductCanvas::merge_selected_curves() {
  finish_curve_command(editor_.paths.merge_selected_curves());
}

void ProductCanvas::show_context_menu(QPointF view, QPoint global) {
  if (editor_.point_tags.point_tag_editing()) return;
  if (show_grid_warp_animation_menu(view, global)) return;
  if (show_text_geometry_animation_menu(view, global)) return;
  if (show_path_shape_animation_menu(view, global)) return;
  if (show_parameter_handle_animation_menu(view, global)) return;
  if (corner_tool_active_) {
    if (const auto hit = hit_path_component(view);
        hit && hit->component == core::PathComponent::anchor) {
      const core::PathComponentRef component{*editor_.session.selection().primary,
          hit->contour, hit->anchor, core::PathComponent::anchor};
      if (std::ranges::find(corner_selected_components(), component) == corner_selected_components().end()) {
        if (primitive_corner_preview_) primitive_corner_preview_->selected = {component};
        else (void)editor_.paths.select_path_component(component, core::SelectionGesture::replace);
      }
      selected_path_component_ = *hit;
      QMenu menu(this);
      populate_background_menu(menu, view);
      auto* remove = menu.addAction(QStringLiteral("Remove live corner"));
      remove->setEnabled(core::find_curve(editor_.session.document(), component.owner) != nullptr);
      connect(remove, &QAction::triggered, this, [this] {
        ui::run_field_menu_command(this, this, [this] {
          const auto result = editor_.paths.remove_selected_live_corners();
          if (!result.ok) failed_(QString::fromStdString(result.message));
          else { submit_scene_and_overlays(); changed_(); }
        });
      });
      append_path_point_animation_menu(menu, this,
          primitive_corner_preview_ ? !corner_selected_components().empty()
                                    : !editor_.paths.path_point_animation_addresses(true).empty(),
          [this] { return set_point_keys(); },
          [this] { submit_scene_and_overlays(); changed_(); }, failed_);
      menu.exec(global);
      return;
    }
  }
  if (node_tool_active_) {
    if (const auto hit = hit_path_component(view)) {
      selected_path_component_ = *hit;
      if (std::ranges::none_of(editor_.session.selected_path_components(), [&](const auto& selected) {
            return selected.anchor == hit->anchor;
          }))
        (void)editor_.paths.select_path_component(core::PathComponentRef{
            *editor_.session.selection().primary, hit->contour, hit->anchor, hit->component});
      submit_scene();
      QMenu menu(this);
      populate_background_menu(menu, view);
      const std::array<std::pair<const char*, core::PathNodeAction>, 12> actions{{
          {"Sharp", core::PathNodeAction::sharp},
          {"Unround Corner", core::PathNodeAction::unround_corner},
          {"Restore Live Corner", core::PathNodeAction::restore_live_corner},
          {"Smooth", core::PathNodeAction::smooth},
          {"Break handles", core::PathNodeAction::break_handles},
          {"Link handles", core::PathNodeAction::link_handles},
          {"Equal handles", core::PathNodeAction::equal_handles},
          {"Open at selected node", core::PathNodeAction::open_at_selected},
          {"Reverse subpath", core::PathNodeAction::reverse_subpath},
          {"Add node after selected", core::PathNodeAction::add_after_selected},
          {"Straighten following segment", core::PathNodeAction::straighten_following_segment},
          {"Delete selected node", core::PathNodeAction::delete_selected}}};
      for (const auto& [label, command] : actions) {
        auto* action = menu.addAction(QString::fromLatin1(label));
        connect(action, &QAction::triggered, this,
                [this, command] {
                  ui::run_field_menu_command(this, this,
                      [this, command] { apply_path_node_action(command); });
                });
      }
      menu.addSeparator();
      append_path_point_binding_action(menu, this, editor_,
          [this] { submit_scene_and_overlays(); changed_(); }, failed_);
      append_path_point_animation_menu(menu, this, !editor_.paths.path_point_animation_addresses(false).empty(),
          [this] { return set_point_keys(); },
          [this] { submit_scene_and_overlays(); changed_(); }, failed_);
      menu.exec(global);
      return;
    }
  }

  const auto targets = canvas_pick_candidates(view);
  auto top = active_nested_edit_target_at(view);
  if (!top && !targets.empty()) top = targets.front();
  // A track marker of the shown tracker (WRAP-A #20): the track's own menu. Artwork over it claims the click.
  if (const auto marker = tracking_marker_at(editor_, current_projection(), view);
      marker && (!top || *top == marker->footage || *top == marker->tracker)) {
    QMenu menu(this);
    populate_tracking_marker_menu(menu, this, editor_, *marker, [this] { submit_scene_and_overlays(); changed_(); }, failed_);
    update_overlays(); changed_();  // the clicked track may have been selected
    // The plate's ordinary menu stays reachable over dense markers: opening the Canvas submenu selects what a
    // right-click there selects and shows that menu (WRAP-A fix #20).
    if (top) {
      menu.addSeparator();
      auto* canvas_menu = menu.addMenu(QStringLiteral("Canvas"));
      canvas_menu->setObjectName(QStringLiteral("tracking.marker-menu.canvas"));
      canvas_menu->menuAction()->setToolTip(attribute_tooltip(canvas_menu->objectName()));
      connect(canvas_menu, &QMenu::aboutToShow, canvas_menu, [this, canvas_menu, view, top = *top, targets] {
        if (!canvas_menu->isEmpty()) return;
        if (std::ranges::find(editor_.session.selection().ordered, top) == editor_.session.selection().ordered.end()) {
          (void)editor_.session.select(top, core::SelectionGesture::replace);
          changed_(); update_overlays();
        }
        populate_object_canvas_menu(*canvas_menu, view, top, targets);
      });
    }
    menu.exec(global);
    return;
  }
  // A landmark ring of the selected tracker's cloud on the bare plate (TRACK-003 T3b fix M4): the
  // ordinary menu, the selection kept, plus a Landmark submenu. Artwork over it claims the click.
  auto landmark = scene_landmark_at(editor_, current_projection(), view);
  if (landmark && top && *top != landmark->footage && *top != landmark->tracker) landmark.reset();
  // A drawn residual or landmark of the shown solve (TRACK-004 T4c): the same, plus an Observation submenu.
  auto repair = tracking_repair_at(editor_, current_projection(), view);
  if (repair && top && *top != repair->footage && *top != repair->tracker) repair.reset();
  if (top && !landmark && !repair && std::ranges::find(editor_.session.selection().ordered, *top) ==
                 editor_.session.selection().ordered.end()) {
    (void)editor_.session.select(*top, core::SelectionGesture::replace);
    changed_(); update_overlays();
  }
  if (!top) { show_overlap_menu(view, global); return; }
  QMenu menu(this);
  populate_object_canvas_menu(menu, view, *top, targets, [&](QMenu& into) {
    if (landmark) add_scene_landmark_menu(into, editor_, *landmark, [this] { submit_scene_and_overlays(); changed_(); }, failed_);
    if (repair) add_tracking_repair_menu(into, editor_, *repair, [this] { submit_scene_and_overlays(); changed_(); }, failed_);
  });
  menu.exec(global);
}

namespace {
const QString kPrimitiveNodeQuestion = QStringLiteral("nodeToolConvertPrimitive");
}  // namespace

// The outline is rebuilt from the displayed (animated) primitive on each use, so it
// always matches the drawn shape; it is never stored as path intent.
std::optional<core::PathIntent> ProductCanvas::node_tool_primitive_outline() const {
  const auto& selection = editor_.session.selection();
  if (!node_tool_active_ || selection.ordered.size() != 1 || !selection.primary ||
      editor_.point_tags.point_tag_editing())
    return std::nullopt;
  const auto& document = editor_.session.displayed_document();
  const auto* primitive = document.find_primitive(*selection.primary);
  if (!primitive) return std::nullopt;
  return core::editable_path_from_canonical(
      core::make_primitive_path(core::artboard_sized_primitive(document, *primitive)),
      primitive->id, primitive->name, primitive->transform, std::nullopt, {});
}

bool ProductCanvas::hit_node_tool_primitive(QPointF view) const {
  const auto outline = node_tool_primitive_outline();
  if (!outline) return false;
  const auto projection = current_projection();
  const auto close_to = [&](core::Point local) {
    const auto world = map_parameter_point_to_world(outline->id, local);
    if (!world) return false;
    const auto projected = projection.world_to_view(*world);
    return std::hypot(projected.x - view.x(), projected.y - view.y()) <= 8.0;
  };
  for (const auto& contour : outline->contours) {
    for (const auto& anchor : contour.anchors)
      if (close_to(anchor.position)) return true;
  }
  const auto pointer_world = projection.view_to_world({view.x(), view.y()});
  const auto pointer_local = unmap_parameter_point_from_world(outline->id, pointer_world);
  const auto nearest = pointer_local ? core::nearest_path_segment(*outline, *pointer_local)
                                     : std::nullopt;
  return nearest && close_to(nearest->point);
}

// A press on a primitive's points or segments edits nothing. It asks once
// whether to convert, unless the question was dismissed for this primitive.
bool ProductCanvas::refuse_primitive_node_edit(QPointF view) {
  if (hit_transform_handle(view) || !hit_node_tool_primitive(view)) return false;
  const core::Uuid owner = *editor_.session.selection().primary;
  if (primitive_node_question_dismissed_ == owner || primitive_node_question_owner_ == owner)
    return true;
  primitive_node_question_owner_ = owner;
  scale_notice_->ask({kPrimitiveNodeQuestion,
      QStringLiteral("This object is currently parametric and can't be edited. Convert it to an editable shape?"),
      QStringLiteral("lock"), QStringLiteral("Convert primitive question"),
      QStringLiteral("Convert"), QStringLiteral("Dismiss"),
      QStringLiteral("NodeToolConvertPrimitive"), QStringLiteral("NodeToolConvertPrimitiveDismiss"),
      [this] {
        primitive_node_question_owner_.reset();
        convert_selection_to_curves();
      },
      [this, owner] {
        primitive_node_question_owner_.reset();
        primitive_node_question_dismissed_ = owner;
      }});
  return true;
}

// The question and its dismissal last while the Node tool keeps this primitive selected.
void ProductCanvas::sync_primitive_node_question() {
  const auto& selection = editor_.session.selection();
  const bool primitive = node_tool_active_ && selection.ordered.size() == 1 && selection.primary &&
      editor_.session.document().find_primitive(*selection.primary) != nullptr;
  const auto current = primitive ? selection.primary : std::optional<core::Uuid>{};
  if (primitive_node_question_dismissed_ != current) primitive_node_question_dismissed_.reset();
  if (primitive_node_question_owner_ && primitive_node_question_owner_ != current) {
    primitive_node_question_owner_.reset();
    scale_notice_->withdraw(kPrimitiveNodeQuestion);
  }
}

}  // namespace vecto::ui::windows
