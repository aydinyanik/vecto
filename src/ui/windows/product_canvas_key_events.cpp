#include "fx_stage_preview.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "product_canvas.hpp"
#include "character_edit_state.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "../system_cursor.hpp"
#include "hotkey_preferences.hpp"

namespace vecto::ui::windows {

void ProductCanvas::keyPressEvent(QKeyEvent* event) {
  // Clone Stamp's Alt cursor and preview follow the key, not only the next pointer move.
  if (event->key() == Qt::Key_Alt && !event->isAutoRepeat()) {
    clone_stamp_alt_ = true;
    if (paint_field_tool_active_ && paint_layer_base_mode() == core::PaintStrokeMode::clone) submit_scene_and_overlays();
  }
  if (pixel_marquee_modifier_key(event, true)) return;
  if (event->key() == Qt::Key_Escape && zoom_gesture_.key(event)) return;
  if (rotate_gesture_.key(event)) return;
  if (event->key() == Qt::Key_Escape && selection_transform_.key(event)) return;
  if (event->key() == Qt::Key_Escape && artboard_grid_drag_) {
    cancel_artboard_grid_drag();
    event->accept();
    return;
  }
  if (dimension_tool_ && event->key() == Qt::Key_Escape) { activate_move_tool(false); event->accept(); return; }
  if (blob_brush_tool_active_ && (event->key() == Qt::Key_Control || event->key() == Qt::Key_Shift)) submit_scene();  // eraser/smooth ring
  // Shift shows or hides the Paint tool's straight-line preview.
  if (paint_field_tool_active_ && (event->key() == Qt::Key_Shift || event->key() == Qt::Key_Control ||
                                   event->key() == Qt::Key_Alt))
    submit_scene_and_overlays();
  if (!editor_.session.text_edit() && handle_navigation_shortcut(event)) return;
  if (event->key() == Qt::Key_Escape && editor_.tracking.scene_pick().kind != core::TrackingCommands::ScenePickKind::none) {
    editor_.tracking.cancel_scene_pick(); editor_.tracking.status("Scene pick cancelled");  // TRACK-003 T3b
    update_overlays(); changed_(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && (editor_.tracking.armed_footage() || editor_.tracking.progress().running)) {
    editor_.tracking.disarm(); editor_.tracking.stop(); submit_scene_and_overlays(); changed_(); event->accept(); return;
  }
  if (pixel_selection_key(event)) return;
  if (event->key() == Qt::Key_Escape && shift_trace_release(true)) { event->accept(); return; }
  if (freeform_key(event, true)) return;
  if (event->key() == Qt::Key_Escape && !pencil_cleanup_preview_.empty()) {
    cancel_pencil_cleanup_preview(); event->accept(); return;
  }
  if ((spatial_view_drag_ || spatial_move_drag_) && (event->key()==Qt::Key_Escape ||
      event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo))) {
    end_spatial_viewport_gesture({},true); event->accept(); return;
  }
  if (camera_navigation_key(event, true)) return;
  if (event->key()==Qt::Key_Escape && spatial_drag_) {
    end_spatial_navigation({},true); event->accept(); return;
  }
  if (motion_key_drag_ && (event->key() == Qt::Key_Escape ||
      event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo))) {
    cancel_motion_keys(); event->accept(); return;
  }
  if (hotkeys().matches("PerspectiveNextPlane", *event) || hotkeys().matches("PerspectivePreviousPlane", *event)) {
    cycle_perspective_plane(hotkeys().matches("PerspectivePreviousPlane", *event));
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && (move_shortcut_held_ || move_shortcut_drag_)) {
    cancel_move_shortcut(); event->accept(); return;
  }
  if ((event->key() == Qt::Key_Shift || event->key() == Qt::Key_Alt) && primitive_press_view_) {
    if (!event->isAutoRepeat()) {
      primitive_modifiers_ = event->modifiers();
      primitive_modifiers_ |= event->key() == Qt::Key_Shift ? Qt::ShiftModifier : Qt::AltModifier;
      gesture_updates_.begin_gesture();
      gesture_updates_.flush(pointer_view_.value_or(*primitive_press_view_));
    }
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && primitive_tool_kind_) {
    if (primitive_press_view_) cancel_primitive_draw();
    else activate_move_tool();
    event->accept(); return;
  }
  if(event->key()==Qt::Key_Escape&&rig_drag_){finish_rig_drag(false);event->accept();return;}
  if (event->key() == Qt::Key_Escape && !retarget_canvas_state().armed.empty()) {
    set_retarget_armed({});
    status_changed_(QStringLiteral("Picking ended"));
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && character_edit_state().picking) {
    set_character_picking(false);
    status_changed_(QStringLiteral("Picking ended"));
    event->accept(); return;
  }
  if(event->key()==Qt::Key_Escape&&rig_chain_pick_){rig_chain_pick_.reset();unsetCursor();status_changed_(QStringLiteral("Add IK canceled"));update_overlays();event->accept();return;}
  if(event->key()==Qt::Key_Escape&&hinge_drag_){(void)editor_.session.cancel_transaction();hinge_drag_.reset();active_snap_.reset();releaseMouse();submit_scene();changed_();event->accept();return;}
  if (event->key() == Qt::Key_Control || event->key() == Qt::Key_Shift) {
    handle_modifiers_ = event->modifiers();
    if (event->key() == Qt::Key_Control) handle_modifiers_ |= Qt::ControlModifier;
    if (event->key() == Qt::Key_Shift) handle_modifiers_ |= Qt::ShiftModifier;
    if (active_handle_ && is_corner_pin_handle(*active_handle_)) {
      gesture_updates_.begin_gesture();
      gesture_updates_.flush(pointer_view_.value_or(handle_last_view_));
    } else if (active_handle_ && (*active_handle_ == TransformHandle::rotate ||
                                *active_handle_ == TransformHandle::field_rotation))
      apply_handle_sample(handle_last_view_);
    else if (dragging_ && pointer_view_) move_to(*pointer_view_);
    else if (pen_tool_active_ && pointer_view_) {
      update_pen_snap(pen_gesture_active_ ? pen_press_view_ : *pointer_view_,
                      handle_modifiers_);
      submit_scene();
    }
  }
  if (event->key() == Qt::Key_Escape &&
      (marquee_active_ || path_marquee_press_)) {
    marquee_active_ = false;
    path_marquee_press_.reset();
    releaseMouse(); submit_scene_and_overlays();
    event->accept(); return;
  }
  if (editor_.point_tags.point_tag_editing()) {
    if (event->key() == Qt::Key_Escape) {
      (void)editor_.point_tags.set_point_tag_editing(false);
      submit_scene_and_overlays(); changed_(); event->accept(); return;
    }
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace ||
        (event->key() >= Qt::Key_Left && event->key() <= Qt::Key_Down)) {
      event->accept(); return;
    }
  }
  if (event->key() == Qt::Key_Escape && stroke_width_drag_) {
    cancel_stroke_width_drag(); event->accept(); return;
  }
  if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) &&
      stroke_width_tool_active_) {
    (void)delete_selected_stroke_width_knot();
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && stroke_width_tool_active_) {
    activate_move_tool(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && bone_draw_mode_) {
    bone_draw_mode_.reset();
    unsetCursor();
    status_changed_({});
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape &&
      (blend_tool_active_ || blend_spine_pick_)) {
    cancel_blend_tool(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && shape_builder_tool_active_ &&
      (shape_builder_gesture_active_ || shape_builder_plan_)) {
    if (shape_builder_gesture_active_) complete_shape_builder_gesture(true);
    else cancel_shape_builder_session();
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && gradient_sampling_) {
    cancel_gradient_sampling(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && point_cloud_gesture_) {
    cancel_point_cloud_stroke(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && paint_line_resize_) {
    cancel_paint_line_resize();  // the line goes back to the size it had
    releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && paint_field_gesture_) {
    cancel_paint_field_stroke(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && (point_cloud_tool_active_ || paint_field_tool_active_)) {
    activate_move_tool(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && blob_brush_resize_pointer({}, {}, 3)) { releaseMouse(); event->accept(); return; }
  if (event->key() == Qt::Key_Escape && twirl_pointer({}, {}, 3)) { releaseMouse(); event->accept(); return; }
  if (event->key() == Qt::Key_Escape && pencil_gesture_active_) {
    cancel_pencil_stroke(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && pencil_tool_active_ &&
      !path_drag_ && !path_segment_drag_) {
    activate_move_tool(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && pen_gesture_active_) {
    pen_gesture_active_ = false; pen_hover_view_.reset(); releaseMouse(); submit_scene();
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && pen_tool_active_ && editor_.paths.pen_session()) {
    (void)editor_.paths.finish_pen_path(); submit_scene_and_overlays(); changed_();
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Enter && pen_tool_active_ && editor_.paths.pen_session()) {
    (void)editor_.paths.finish_pen_path(); submit_scene_and_overlays(); changed_();
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Backspace && pen_tool_active_ && editor_.paths.pen_session() &&
      event->modifiers() == Qt::NoModifier) {
    if (editor_.session.undo().ok) {
      const auto& primary = editor_.session.primary_path_component();
      selected_path_component_ = primary
          ? std::optional<PathComponentHit>{{primary->contour, primary->anchor,
                                              primary->component}}
          : std::nullopt;
      submit_scene_and_overlays(); changed_();
    }
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && pen_tool_active_ &&
      editor_.session.primary_path_component()) {
    (void)editor_.paths.select_path_component(std::nullopt);
    selected_path_component_.reset(); submit_scene_and_overlays(); changed_();
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && pen_tool_active_) {
    activate_move_tool(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && corner_tool_active_ &&
      !corner_radius_drag_) {
    activate_move_tool(); event->accept(); return;
  }
  if ((node_tool_active_ || pen_tool_active_ || pencil_tool_active_) &&
      editor_.session.primary_path_component() &&
      (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right ||
       event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
    const auto selected = *editor_.session.primary_path_component();
    const auto* path = editor_.session.document().find_path(selected.owner);
    const auto contour = path ? std::ranges::find(path->contours, selected.contour,
                                                   &core::PathContourIntent::id)
                              : std::vector<core::PathContourIntent>::const_iterator{};
    const auto anchor = path && contour != path->contours.end()
        ? std::ranges::find(contour->anchors, selected.anchor, &core::PathAnchorIntent::id)
        : std::vector<core::PathAnchorIntent>::const_iterator{};
    if (path && contour != path->contours.end() && anchor != contour->anchors.end()) {
      core::Point target = anchor->position;
      if (selected.component == core::PathComponent::incoming_handle && anchor->incoming)
        target = {target.x + anchor->incoming->x, target.y + anchor->incoming->y};
      if (selected.component == core::PathComponent::outgoing_handle && anchor->outgoing)
        target = {target.x + anchor->outgoing->x, target.y + anchor->outgoing->y};
      const double step = event->modifiers().testFlag(Qt::ShiftModifier) ? 10.0 : 1.0;
      if (event->key() == Qt::Key_Left) target.x -= step;
      if (event->key() == Qt::Key_Right) target.x += step;
      if (event->key() == Qt::Key_Up) target.y -= step;
      if (event->key() == Qt::Key_Down) target.y += step;
      if (editor_.session.begin_transaction("Nudge Path Component").ok) {
        (void)editor_.paths.stream_path_component(selected.owner, selected.contour,
            selected.anchor, selected.component, target,
            event->modifiers().testFlag(Qt::AltModifier));
        (void)editor_.session.commit_transaction();
        submit_scene_and_overlays(); changed_();
      }
    }
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && artistic_text_handle_drag_) {
    cancel_artistic_text_handle_drag(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && path_segment_drag_) {
    cancel_path_segment_drag(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && focus_drag_) {
    finish_focus_handle_drag(false); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && corner_radius_drag_) {
    cancel_corner_radius_drag(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && path_drag_) {
    cancel_path_component_drag(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && path_gradient_drag_) {
    cancel_path_gradient_stop_drag(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && gradient_tool_draw_) {
    cancel_gradient_tool_draw(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && material_gradient_drag_) {
    cancel_material_gradient_drag(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && active_handle_) {
    cancel_handle_drag(); releaseMouse(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && gradient_tool_active_) {
    activate_move_tool(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && text_frame_active_) {
    text_frame_active_ = false; releaseMouse(); submit_scene();
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && artistic_text_tool_active_ &&
      !editor_.session.text_edit()) {
    activate_move_tool(); event->accept(); return;
  }
  if (editor_.session.text_edit()) {
    if (event->key() == Qt::Key_Escape) {
      if (!editor_.session.text_edit()->composition.empty()) (void)editor_.text.cancel_ime_composition();
      else (void)editor_.text.cancel_text_edit();
      submit_scene_and_overlays(); changed_(); event->accept(); return;
    }
    QWidget::keyPressEvent(event); return;
  }
  if (event->key() == Qt::Key_Escape && dragging_) {
    cancel_selection_move(); event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && leave_canvas_group()) {
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && editor_.drawing_layers.tween_bar_layer()) {
    editor_.drawing_layers.close_tween_bar(); changed_(); event->accept(); return;
  }
  if (handle_tool_shortcut(event)) return;
  QWidget::keyPressEvent(event);
}

bool ProductCanvas::handle_tool_shortcut(QKeyEvent* event) {
  if (zoom_gesture_.key(event)) return true;
  if (selection_transform_.key(event)) return true;
  if (handle_navigation_shortcut(event)) return true;
  if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) && pixel_selection_key(event)) return true;
  // An open A/B comparison owns its Flip key (X by default) before tool keys.
  if (fx_stage_preview && fx_stage_preview->flip_key(*event)) return true;
  if (camera_navigation_mode_!=CameraNavigationMode::edit) return false;
  if (event->type() == QEvent::KeyRelease) {
    if (event->key() != move_shortcut_key_ || !move_shortcut_held_) return false;
    if (!event->isAutoRepeat()) {
      const bool tap = !move_shortcut_used_;
      move_shortcut_held_ = false;
      move_shortcut_used_ = false;
      if (!move_shortcut_drag_) restore_move_shortcut_cursor();
      if (tap && spatial_move_layout()) {
        // A 3D selection already showing its gizmo: V cycles the Move gizmo and every gizmo
        // (instead of switching the Move tool to Handles, which hides the gizmo).
        set_spatial_gizmo(spatial_gizmo_mode_ == core::SpatialGizmoMode::move ? core::SpatialGizmoMode::all
                                                                              : core::SpatialGizmoMode::move);
      } else if (tap) {
        activate_move_tool();
        if (spatial_move_context(true)) set_spatial_gizmo(core::SpatialGizmoMode::move);
      }
    }
    event->accept(); return true;
  }
  if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) return false;
  const auto matches = [event](const char* id) { return hotkeys().matches(QString::fromLatin1(id), *event); };
  const auto activate = [this, event](auto action) {
    event->accept();
    // Claim the shortcut before a panel can type-search. Handle each physical
    // press once; key auto-repeat must not toggle the widget mode.
    if (event->type() == QEvent::KeyPress && !event->isAutoRepeat()) {
      if (!hotkeys().matches(QStringLiteral("MoveTool"), *event)) cancel_move_shortcut();
      selection_transform_.cancel();
      zoom_gesture_.cancel();
      action();
    }
    return true;
  };
  if (matches("MoveTool")) return activate([this, event] {
      if (move_shortcut_held_ || dragging_ || active_handle_ || QWidget::mouseGrabber() == this) return;
      // Defer the tap until release so a held drag never deactivates the user's
      // drawing tool or toggles its remembered box/Handles mode.
      move_shortcut_held_ = true;
      move_shortcut_key_ = event->key();
      move_shortcut_used_ = false;
      if (!move_shortcut_cursor_) move_shortcut_cursor_ = cursor();
      setFocus(Qt::ShortcutFocusReason);
      setCursor(system_cursor(Qt::SizeAllCursor));
    });
  // Color Sets cycle only while painting; elsewhere X does nothing.
  if (paint_brush_tool_active() && matches("ColorSetNext")) return activate([this] { cycle_color_set(1); });
  if (paint_brush_tool_active() && matches("ColorSetPrevious")) return activate([this] { cycle_color_set(-1); });
  // Protect Alpha follows the selected Paint Layers and Drawing Layers, under any tool.
  if (matches("ProtectAlpha") && !editor_.paint_layers.protect_alpha_targets(editor_.session.selection().ordered).empty())
    return activate([this] {
      const auto result = editor_.paint_layers.toggle_selection_protect_alpha();
      if (!result.ok) {
        failed_(QString::fromStdString(result.message));
        return;
      }
      status_changed_(editor_.paint_layers.selection_protects_alpha() ? QStringLiteral("Protect Alpha on")
                                                                     : QStringLiteral("Protect Alpha off"));
      changed_();
    });
  // A 3D object's gizmo on the canvas: its 3D Tools key (W) takes the key before the 2D tool's (Blend).
  if (matches("SpatialGizmoSpace") && spatial_move_layout()) return activate([this] { toggle_spatial_gizmo_space(); });
  if (matches("NodeTool")) return activate([this] { activate_node_tool(); });
  if (matches("CornerTool")) return activate([this] { activate_corner_tool(); });
  if (matches("PenTool")) return activate([this] { activate_pen_tool(); });
  if (matches("PencilTool")) return activate([this] { activate_pencil_tool(); });
  if (matches("BlobBrushTool")) return activate([this] { activate_blob_brush_tool(); });
  if (matches("KnifeTool")) return activate([this] { activate_knife_tool(); });
  if (matches("StrokeWidthTool")) return activate([this] { activate_stroke_width_tool(); });
  if (matches("TwirlTool")) return activate([this] { activate_twirl_tool(); });
  if (matches("PixelSelectTool")) return activate([this] { activate_pixel_selection_tool(); });
  if (matches("QuickMask")) return activate([this] {
    const auto& document = editor_.session.displayed_document();
    const bool field_selected = std::ranges::any_of(editor_.session.selection().ordered,
        [&document](const auto& id) { return document.find_field(id) != nullptr; });
    if (field_selected) set_field_heat_map_visible(!field_heat_map_visible());
    else set_quick_mask(!quick_mask_);
  });
  if (matches("GradientTool")) return activate([this] { activate_gradient_tool(); });
  if (matches("TextTool")) return activate([this] { activate_text_tool(); });
  if (matches("ArtisticTextTool")) return activate([this] { activate_artistic_text_tool(); });
  if (matches("ShapeBuilderTool")) return activate([this] { activate_shape_builder_tool(); });
  return false;
}

void ProductCanvas::keyReleaseEvent(QKeyEvent* event) {
  if (rotate_gesture_.key(event)) return;
  if (event->key() == Qt::Key_Alt && !event->isAutoRepeat()) {
    clone_stamp_alt_ = false;
    if (paint_field_tool_active_ && paint_layer_base_mode() == core::PaintStrokeMode::clone) submit_scene_and_overlays();
  }
  if (blob_brush_tool_active_ && (event->key() == Qt::Key_Control || event->key() == Qt::Key_Shift)) submit_scene();  // eraser/smooth ring
  // Shift shows or hides the Paint tool's straight-line preview.
  if (paint_field_tool_active_ && (event->key() == Qt::Key_Shift || event->key() == Qt::Key_Control ||
                                   event->key() == Qt::Key_Alt))
    submit_scene_and_overlays();
  if (pixel_marquee_modifier_key(event, false)) return;
  if (handle_navigation_shortcut(event)) return;
  if (freeform_key(event, false)) return;
  if (camera_navigation_key(event, false)) return;
  if (handle_tool_shortcut(event)) return;
  if ((event->key() == Qt::Key_Shift || event->key() == Qt::Key_Alt) && primitive_press_view_) {
    if (!event->isAutoRepeat()) {
      primitive_modifiers_ = event->modifiers();
      primitive_modifiers_.setFlag(event->key() == Qt::Key_Shift ? Qt::ShiftModifier : Qt::AltModifier, false);
      gesture_updates_.begin_gesture();
      gesture_updates_.flush(pointer_view_.value_or(*primitive_press_view_));
    }
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Control || event->key() == Qt::Key_Shift) {
    handle_modifiers_ = event->modifiers();
    if (active_handle_ && is_corner_pin_handle(*active_handle_)) {
      gesture_updates_.begin_gesture();
      gesture_updates_.flush(pointer_view_.value_or(handle_last_view_));
    } else if (active_handle_ && (*active_handle_ == TransformHandle::rotate ||
                                *active_handle_ == TransformHandle::field_rotation))
      apply_handle_sample(handle_last_view_);
    else if (dragging_ && pointer_view_) move_to(*pointer_view_);
    else if (pen_tool_active_ && pointer_view_) {
      update_pen_snap(pen_gesture_active_ ? pen_press_view_ : *pointer_view_,
                      handle_modifiers_);
      submit_scene();
    }
    event->accept();
    return;
  }
  QWidget::keyReleaseEvent(event);
}

void ProductCanvas::restore_move_shortcut_cursor() {
  if (!move_shortcut_cursor_) return;
  setCursor(system_cursor(*move_shortcut_cursor_));
  move_shortcut_cursor_.reset();
}

void ProductCanvas::cancel_move_shortcut() {
  move_shortcut_held_ = false;
  move_shortcut_used_ = false;
  if (move_shortcut_drag_) cancel_selection_move();
  if (transform_box_drag_ && active_handle_) {
    cancel_handle_drag();
    releaseMouse();
  }
  restore_move_shortcut_cursor();
}

void ProductCanvas::activate_knife_tool() {
  activate_pencil_tool();
  knife_tool_active_ = pencil_tool_active_;
  setAccessibleDescription(QStringLiteral(
      "Knife tool active. Select artwork or an existing Knife, then drag to cut. "
      "New Cut Width zero makes a seam. Escape cancels the stroke."));
  status_changed_(QStringLiteral("Knife · select artwork, then draw · K · Escape cancels"));
  update_overlays(); changed_();
}

std::vector<core::DrawItem> ProductCanvas::knife_edit_items() const {
  const auto& document = editor_.session.displayed_document();
  std::vector<core::Uuid> paths;
  for (const auto& selected : editor_.session.selection().ordered) {
    auto knife = std::optional{selected};
    while (knife && !core::is_knife(document, *knife)) knife = document.parent_of(*knife);
    if (!knife || (selected != *knife &&
        core::knife_branch_role(document, *knife, selected) != core::KnifeBranchRole::cutters)) continue;
    for (const auto& id : core::knife_cutter_paths(document, *knife))
      if (std::ranges::find(paths, id) == paths.end()) paths.push_back(id);
  }
  std::vector<core::DrawItem> items;
  for (const auto& id : paths) {
    const auto* path = document.find_path(id);
    const auto world = document.world_matrix(id);
    if (!path || !world) continue;
    core::DrawItem item;
    item.owner = item.source = id; item.world_matrix = *world;
    item.path = std::make_shared<const core::CanonicalPath>(core::make_editable_path(*path));
    const auto b = item.path->bounds;
    const auto stroke = core::base_paint(document, id).stroke;
    const auto half = std::max(stroke ? stroke->width * .5 : 0.0, 1e-6);
    item.local_bounds = {b.x - half, b.y - half, b.width + half * 2, b.height + half * 2};
    item.transformed_bounds = core::transformed_bounds(item.local_bounds, *world);
    item.visual_bounds = item.transformed_bounds;
    item.role = core::DrawRole::stroke; item.paint_visible = true;
    item.stroke = stroke;
    if (const auto* appearance = document.appearance.appearance_of(id))
      for (const auto& entry : appearance->base_entries) if (entry.enabled) {
        auto evaluated = core::evaluate_appearance_entry(entry, {}, {});
        evaluated.source_pressure_profile = path->pressure_profile;
        item.appearance_program.push_back(std::move(evaluated));
      }
    item.appearance_resolved = true;
    items.push_back(std::move(item));
  }
  return items;
}

void ProductCanvas::select_knife_cutter(QPointF view, Qt::KeyboardModifiers modifiers) {
  const auto projection = current_projection();
  const auto world = projection.view_to_world({view.x(), view.y()});
  std::optional<core::Uuid> best;
  double distance = 10.0;
  for (const auto& item : knife_edit_items()) {
    const auto local = core::inverse(item.world_matrix);
    const auto* path = editor_.session.displayed_document().find_path(item.source);
    if (!local || !path || editor_.session.document().effective_lock(path->id, core::LockScope::selection)) continue;
    const auto nearest = core::nearest_path_segment(*path, core::transform_point(*local, world));
    if (!nearest) continue;
    const auto point = projection.world_to_view(core::transform_point(item.world_matrix, nearest->point));
    const double d = std::hypot(point.x - view.x(), point.y - view.y());
    if (d <= distance) { distance = d; best = path->id; }
  }
  if (!best || editor_.session.selection().primary == best) return;
  (void)editor_.session.select(*best, modifiers.testFlag(Qt::ShiftModifier)
      ? core::SelectionGesture::toggle : core::SelectionGesture::replace);
  sync_primitive_corner_preview();
  changed_();
}

void ProductCanvas::append_knife_overlay(renderer::CanvasOverlay& overlay) const {
  if (!knife_tool_active_ && !node_tool_active_ && !corner_tool_active_ && !stroke_width_tool_active_) return;
  for (const auto& item : knife_edit_items()) {
    const auto table = geometry::build_arc_length_table(*item.path, core::EvaluationQuality::interactive);
    for (std::size_t contour = 0; contour < table.contours.size(); ++contour) {
      renderer::PencilPreviewOverlay preview;
      preview.closed = table.contours[contour].closed;
      const auto count = std::clamp<std::size_t>(table.contours[contour].segments.size() * 16, 24, 2048);
      for (std::size_t i = 0; i <= count; ++i)
        preview.points.push_back(core::transform_point(item.world_matrix,
            geometry::path_coordinate_at(table, contour, static_cast<double>(i) / count).point));
      overlay.pencil_cleanup_preview.push_back(std::move(preview));
    }
    if ((node_tool_active_ || corner_tool_active_) && editor_.session.selection().primary != item.source)
      for (const auto& contour : editor_.session.displayed_document().find_path(item.source)->contours)
        for (const auto& anchor : contour.anchors) {
          renderer::PathNodeOverlay node;
          node.anchor = core::transform_point(item.world_matrix, anchor.position);
          node.live_corner = anchor.corner_radius.has_value();
          overlay.path_nodes.push_back(node);
          overlay.show_path_nodes = true;
        }
  }
}

std::array<ProductCanvas::LayoutHandle, 8> ProductCanvas::layout_handles() const {
  std::array<LayoutHandle, 8> handles{};
  if (editor_.session.selection().ordered.size() != 1 || !editor_.session.selection().primary ||
      editor_.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets) return handles;
  const auto id = *editor_.session.selection().primary;
  const auto& doc = editor_.session.displayed_document();
  if (!core::layout_of(doc, id) || doc.effective_lock(id, core::LockScope::transform)) return handles;
  const auto result = core::evaluate_layout(doc, id);
  const auto& s = result.settings;
  const auto f = result.frame, c = result.content_frame;
  const std::string prefix = result.active_variant.empty() ? "layout." : "layout.variant." + result.active_variant + ".override.";
  const auto make = [&](unsigned i, core::Point p, const char* key, const char* label, double value,
                        bool vertical = false, bool reverse = false, bool visible = true) {
    const auto base = "layout." + std::string(key);
    const auto* track = doc.find_container_animation_track(id, base);
    const auto property = track && track->enabled ? base : prefix + key;
    handles[i] = {p, property, QString::fromUtf8(label), value, vertical, reverse, visible};
  };
  make(0, {f.width, f.height / 2}, "width", "Layout Width (Fixed)", s.width, false, false, s.width_policy == core::LayoutSizing::fixed);
  make(1, {f.width / 2, f.height}, "height", "Layout Height (Fixed)", s.height, true, false, s.height_policy == core::LayoutSizing::fixed);
  make(2, {c.x, f.height / 3}, "padding_left", "Left Padding", s.padding_left);
  make(3, {f.width / 3, c.y}, "padding_top", "Top Padding", s.padding_top, true);
  make(4, {c.x + c.width, f.height * 2 / 3}, "padding_right", "Right Padding", s.padding_right, false, true);
  make(5, {f.width * 2 / 3, c.y + c.height}, "padding_bottom", "Bottom Padding", s.padding_bottom, true, true);
  const bool column = s.mode == core::LayoutMode::column;
  core::Point gap{c.x + s.gap / 2, c.y + c.height / 2};
  if (!result.items.empty()) {
    const auto r = result.items.front().slot;
    gap = column ? core::Point{r.x + r.width / 2, r.y + r.height + s.gap / 2}
                 : core::Point{r.x + r.width + s.gap / 2, r.y + r.height / 2};
  }
  make(6, gap, "gap", column ? "Vertical Gap" : "Horizontal Gap", s.gap, column, false, s.mode != core::LayoutMode::anchored);
  core::Point line{c.x + c.width * .75, c.y + s.line_gap / 2};
  if (!result.items.empty()) line.y += result.items.front().slot.height;
  make(7, line, "line_gap", "Line Gap", s.line_gap, true, false,
       s.mode == core::LayoutMode::grid || s.mode == core::LayoutMode::wrap);
  return handles;
}

void ProductCanvas::append_layout_overlay(renderer::CanvasOverlay& overlay) const {
  const auto& doc = editor_.session.displayed_document();
  auto selected = editor_.session.selection().primary;
  const bool own = selected && core::layout_of(doc, *selected);
  if (selected && !own) selected = doc.parent_of(*selected);
  if (selected && !core::layout_of(doc, *selected)) selected.reset();
  if (!selected && !snap_preferences_.show_layout_guides) return;
  core::LayoutEvaluationScope allocation_scope(doc);
  const auto append = [&](const core::Uuid& id, bool all_items) {
    if (!canvas_visible(doc, id)) return;
    const auto world = doc.world_matrix(id);
    if (!world) return;
    const auto layout = core::evaluate_layout(doc, id);
    const auto rect = [&](core::Rect r) {
      std::vector<core::Point> points;
      for (const auto p : {core::Point{r.x, r.y}, core::Point{r.x + r.width, r.y},
                           core::Point{r.x + r.width, r.y + r.height}, core::Point{r.x, r.y + r.height}, core::Point{r.x, r.y}})
        points.push_back(core::transform_point(*world, p));
      overlay.layout_guides.push_back(std::move(points));
    };
    rect(layout.frame); rect(layout.content_frame);
    for (const auto& item : layout.items) {
      if (!all_items && std::ranges::find(editor_.session.selection().ordered, item.owner) == editor_.session.selection().ordered.end()) continue;
      rect(item.slot);
      if (const auto child_world = doc.world_matrix(item.owner)) {
        const auto& c = doc.object_of(item.owner)->layout_item;
        const auto anchor = core::Point{item.slot.x + static_cast<unsigned>(c.anchor_x) * .5 * item.slot.width,
                                       item.slot.y + static_cast<unsigned>(c.anchor_y) * .5 * item.slot.height};
        overlay.layout_guides.push_back({core::transform_point(*world, anchor), core::transform_point(*child_world, {})});
      }
    }
  };
  if (selected) append(*selected, own || snap_preferences_.show_layout_guides);
  if (snap_preferences_.show_layout_guides) {
    for (const auto& group : doc.groups())
      if ((!selected || group.id != *selected) && core::layout_of(doc, group.id)) append(group.id, true);
  }
  if (!own || !canvas_visible(doc, *selected)) return;
  const auto world = doc.world_matrix(*selected);
  if (!world) return;
  const auto handles = layout_handles();
  for (unsigned i = 0; i < handles.size(); ++i) {
    overlay.layout_handles[i] = core::transform_point(*world, handles[i].local);
    overlay.layout_handle_visible[i] = handles[i].visible;
    overlay.layout_symbols[i] = i < 2 ? (i ? HandleSymbol::height : HandleSymbol::width)
        : handles[i].vertical ? HandleSymbol::spacing_y : HandleSymbol::spacing_x;
  }
  if (hovered_handle_ && *hovered_handle_ >= TransformHandle::layout_width && *hovered_handle_ <= TransformHandle::layout_line_gap)
    overlay.layout_hovered_handle = static_cast<unsigned>(*hovered_handle_) - static_cast<unsigned>(TransformHandle::layout_width) + 1;
}

std::optional<TransformHandle> ProductCanvas::hit_layout_handle(QPointF point) const {
  const auto handles = layout_handles();
  if (!editor_.session.selection().primary) return {};
  const auto world = editor_.session.displayed_document().world_matrix(*editor_.session.selection().primary);
  if (!world) return {};
  double closest = renderer::kParameterHandleHitRadius * renderer::kParameterHandleHitRadius;
  std::optional<TransformHandle> result;
  for (unsigned i = 0; i < handles.size(); ++i) {
    if (!handles[i].visible) continue;
    const auto p = current_projection().world_to_view(core::transform_point(*world, handles[i].local));
    const auto distance = std::pow(point.x() - p.x, 2) + std::pow(point.y() - p.y, 2);
    if (distance <= closest) { closest = distance; result = static_cast<TransformHandle>(static_cast<unsigned>(TransformHandle::layout_width) + i); }
  }
  return result;
}

bool ProductCanvas::begin_layout_handle(TransformHandle handle, QPointF point) {
  if (handle < TransformHandle::layout_width || handle > TransformHandle::layout_line_gap) return false;
  const auto world = editor_.session.displayed_document().world_matrix(*editor_.session.selection().primary);
  const auto inverse = world ? core::inverse(*world) : std::nullopt;
  layout_drag_ = layout_handles()[static_cast<unsigned>(handle) - static_cast<unsigned>(TransformHandle::layout_width)];
  if (!inverse || !layout_drag_.visible || !editor_.session.begin_transaction("Layout Canvas Edit").ok) return true;
  active_handle_ = handle;
  gesture_updates_.begin_gesture();
  handle_start_projection_ = current_projection();
  handle_start_world_inverse_ = *inverse;
  handle_start_pointer_local_ = core::transform_point(*inverse, handle_start_projection_.view_to_world({point.x(), point.y()}));
  return true;
}

bool ProductCanvas::apply_layout_handle(QPointF point) {
  if (*active_handle_ < TransformHandle::layout_width || *active_handle_ > TransformHandle::layout_line_gap) return false;
  const auto p = core::transform_point(handle_start_world_inverse_, handle_start_projection_.view_to_world({point.x(), point.y()}));
  auto delta = layout_drag_.vertical ? p.y - handle_start_pointer_local_.y : p.x - handle_start_pointer_local_.x;
  if (layout_drag_.reverse) delta = -delta;
  if (handle_modifiers_.testFlag(Qt::ShiftModifier)) delta *= .1;
  const auto result = editor_.properties.stream_properties({{layout_drag_.property, std::clamp(layout_drag_.value + delta, 0.0, 1000000.0)}});
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else { submit_scene_and_overlays(); }
  return true;
}

std::optional<ProductCanvas::MaterialGradientHandle> ProductCanvas::hit_material_gradient_handle(QPointF view) const {
  const auto overlay = current_renderer_overlay();
  if (!overlay || !overlay->show_material_gradient) return std::nullopt;
  const auto projection = current_projection();
  const auto origin = projection.world_to_view(overlay->material_gradient_origin);
  const auto axis = projection.world_to_view(overlay->material_gradient_axis);
  const core::Point center = overlay->material_gradient_move_origin
      ? core::Point{origin.x, origin.y}
      : core::Point{(origin.x + axis.x) * 0.5, (origin.y + axis.y) * 0.5};
  const double start = std::hypot(origin.x - view.x(), origin.y - view.y());
  const double end = std::hypot(axis.x - view.x(), axis.y - view.y());
  if (overlay->material_gradient_move_origin) {
    if (start <= 14.0) return MaterialGradientHandle::center;
    if (end <= 10.0) return MaterialGradientHandle::end;
  } else {
    if (start <= 10.0 || end <= 10.0)
      return start <= end ? MaterialGradientHandle::start : MaterialGradientHandle::end;
    if (std::hypot(center.x - view.x(), center.y - view.y()) <= 14.0)
      return MaterialGradientHandle::center;
  }
  return std::nullopt;
}

bool ProductCanvas::begin_material_gradient_drag(QPointF view) {
  const auto hit = hit_material_gradient_handle(view);
  if (!hit || !editor_.session.selection().primary) return false;
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  active_snap_.reset();
  for (const auto& draw : gradient_draw_items()) {
    if (draw.owner != *editor_.session.selection().primary &&
        draw.source != *editor_.session.selection().primary) continue;
    const auto* entry = material_gradient_entry(draw);
    if (!entry) continue;
    const auto selected = appearance_entry_owner(draw, *entry, *editor_.session.selection().primary);
    if (!selected) continue;
    if (!editor_.session.begin_transaction("Move Gradient Mapping").ok) return false;
    material_gradient_drag_ = {*selected, draw.owner, *hit,
        entry->kind == core::AppearanceEntryKind::stroke && entry->path_length_material.has_value()};
    grabMouse(); return true;
  }
  return false;
}

void ProductCanvas::update_material_gradient_drag(QPointF view) {
  if (!material_gradient_drag_) return;
  const core::EvaluatedAppearanceEntry* gradient{};
  for (const auto& draw : gradient_draw_items()) {
    if (draw.owner != material_gradient_drag_->draw_owner) continue;
    const auto find = [&](const auto& entries) {
      return std::ranges::find(entries, material_gradient_drag_->selection.entry,
                               &core::EvaluatedAppearanceEntry::entry);
    };
    auto direct = find(draw.appearance_program);
    if (direct != draw.appearance_program.end()) gradient = &*direct;
    if (!gradient) for (const auto& style : draw.style_program) {
      auto found = find(style.entries);
      if (found != style.entries.end()) { gradient = &*found; break; }
    }
    if (gradient) break;
  }
  if (!gradient) return;
  const auto mapping_inverse = core::inverse(gradient->material.mapping_transform);
  if (!mapping_inverse) return;
  core::Point source_origin = core::transform_point(*mapping_inverse, {0.0, 0.0});
  core::Point source_axis = core::transform_point(*mapping_inverse, {1.0, 0.0});
  const auto pointer_world = snap_handle_world(
      current_projection().view_to_world({view.x(), view.y()}),
      QGuiApplication::keyboardModifiers());
  core::Point pointer_source;
  const bool noise=gradient->material.type==core::FillMaterialType::noise;
  if (!noise && gradient->material.mapping_space == core::MappingSpace::world) {
    pointer_source = {pointer_world.x, -pointer_world.y};
  } else {
    const auto world_inverse = core::inverse(gradient->mapping_world);
    if (!world_inverse || (!noise && (gradient->mapping_bounds.width == 0.0 ||
        gradient->mapping_bounds.height == 0.0))) return;
    auto source_world = std::optional{pointer_world};
    if (editor_.session.selection().primary) if (const auto plane = core::perspective_ancestor(
        editor_.session.displayed_document(), *editor_.session.selection().primary, core::PerspectiveRole::plane))
      if (const auto mapping = core::perspective_plane_mapping(editor_.session.displayed_document(), *plane))
        source_world = mapping->world_to_source_world.map(pointer_world);
    if (!source_world) return;
    const auto local = core::transform_point(*world_inverse, *source_world);
    if (noise) pointer_source=core::transform_point(core::scalar_noise_mapping_transform(
        gradient->material.noise.mapping,gradient->mapping_bounds,gradient->mapping_world),local);
    else pointer_source = {
        (local.x - gradient->mapping_bounds.x) / gradient->mapping_bounds.width,
        1.0 - (local.y - gradient->mapping_bounds.y) / gradient->mapping_bounds.height};
  }
  if (material_gradient_drag_->handle == MaterialGradientHandle::start) {
    source_origin = pointer_source;
  } else if (material_gradient_drag_->handle == MaterialGradientHandle::end) {
    source_axis = pointer_source;
  } else {
    const bool move_origin = gradient->material.type !=
        core::FillMaterialType::linear_gradient;
    const core::Point move_handle = move_origin
        ? source_origin
        : core::Point{(source_origin.x + source_axis.x) * 0.5,
                      (source_origin.y + source_axis.y) * 0.5};
    const core::Point translation{pointer_source.x - move_handle.x,
                                  pointer_source.y - move_handle.y};
    source_origin = {source_origin.x + translation.x,
                     source_origin.y + translation.y};
    source_axis = {source_axis.x + translation.x,
                   source_axis.y + translation.y};
  }
  const core::Point delta{source_axis.x - source_origin.x,
                          source_axis.y - source_origin.y};
  const double length_squared = delta.x * delta.x + delta.y * delta.y;
  if (length_squared <= 1.0e-12) return;
  core::AffineTransform mapping{delta.x / length_squared,
                                -delta.y / length_squared,
                                delta.y / length_squared,
                                delta.x / length_squared};
  mapping.tx = -(mapping.a * source_origin.x + mapping.c * source_origin.y);
  mapping.ty = -(mapping.b * source_origin.x + mapping.d * source_origin.y);
  const auto result = material_gradient_drag_->path_gradient
      ? editor_.appearance.set_path_gradient_mapping(material_gradient_drag_->selection, mapping)
      : editor_.appearance.set_material_properties(
            {material_gradient_drag_->selection}, {.mapping_transform = mapping});
  if (result.ok) submit_scene();
}

void ProductCanvas::finish_material_gradient_drag(QPointF view) {
  if (!material_gradient_drag_) return;
  update_material_gradient_drag(view);
  active_snap_.reset();
  material_gradient_drag_.reset();
  (void)editor_.session.commit_transaction();
  submit_scene_and_overlays(); update_handle_hover(view); changed_();
}

void ProductCanvas::cancel_material_gradient_drag() {
  if (!material_gradient_drag_) return;
  active_snap_.reset();
  material_gradient_drag_.reset();
  (void)editor_.session.cancel_transaction();
  submit_scene_and_overlays();
}

}  // namespace vecto::ui::windows
