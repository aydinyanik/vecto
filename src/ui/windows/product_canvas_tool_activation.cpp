#include "product_canvas.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

void ProductCanvas::activate_text_tool() {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  artistic_text_tool_active_ = false;
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  cancel_pencil_tool_state();
  blend_tool_active_ = false; blend_spine_pick_.reset(); blend_sources_.clear();
  gradient_tool_active_ = false;
  shape_builder_tool_active_ = false;
  shape_builder_plan_.reset(); shape_builder_selected_.clear();
  shape_builder_hovered_.reset(); shape_builder_gesture_active_ = false;
  pen_tool_active_ = false;
  pen_hover_view_.reset();
  (void)editor_.paths.deactivate_pen();
  node_tool_active_ = false;
  corner_tool_active_ = false;
  selected_path_component_.reset();
  text_tool_active_ = true;
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Text tool active; click for point text or drag to create an area text frame"));
  changed_();
}

void ProductCanvas::activate_artistic_text_tool() {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  cancel_pencil_tool_state();
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  blend_tool_active_ = false;
  blend_spine_pick_.reset();
  blend_sources_.clear();
  gradient_tool_active_ = false;
  shape_builder_tool_active_ = false;
  shape_builder_plan_.reset();
  shape_builder_selected_.clear();
  shape_builder_hovered_.reset();
  shape_builder_gesture_active_ = false;
  pen_tool_active_ = false;
  pen_hover_view_.reset();
  (void)editor_.paths.deactivate_pen();
  node_tool_active_ = false;
  corner_tool_active_ = false;
  selected_path_component_.reset();
  text_tool_active_ = false;
  artistic_text_tool_active_ = true;
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Artistic Text tool active; click a Curve or parametric shape to create live text"));
  update_overlays();
  changed_();
}

void ProductCanvas::activate_node_tool() {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  artistic_text_tool_active_ = false;
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  cancel_pencil_tool_state();
  blend_tool_active_ = false; blend_spine_pick_.reset(); blend_sources_.clear();
  gradient_tool_active_ = false;
  shape_builder_tool_active_ = false;
  shape_builder_plan_.reset(); shape_builder_selected_.clear();
  shape_builder_hovered_.reset(); shape_builder_gesture_active_ = false;
  pen_tool_active_ = false;
  pen_hover_view_.reset();
  (void)editor_.paths.deactivate_pen(true);
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  text_tool_active_ = false;
  corner_tool_active_ = false;
  node_tool_active_ = true;
  setCursor(system_cursor(Qt::ArrowCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Node tool active; select anchors and handles, then right click an anchor for node commands"));
  update_overlays();
  changed_();
}

void ProductCanvas::activate_corner_tool() {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  artistic_text_tool_active_ = false;
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  cancel_pencil_tool_state();
  blend_tool_active_ = false; blend_spine_pick_.reset(); blend_sources_.clear();
  gradient_tool_active_ = false;
  shape_builder_tool_active_ = false;
  shape_builder_plan_.reset(); shape_builder_selected_.clear();
  shape_builder_hovered_.reset(); shape_builder_gesture_active_ = false;
  pen_tool_active_ = false;
  pen_hover_view_.reset();
  (void)editor_.paths.deactivate_pen();
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  text_tool_active_ = false;
  node_tool_active_ = false;
  corner_tool_active_ = true;
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Corner tool active; select cusp anchors and drag along the corner bisector to edit nondestructive live radii"));
  update_overlays();
  changed_();
}

void ProductCanvas::activate_pen_tool() {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  artistic_text_tool_active_ = false;
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  cancel_pencil_tool_state();
  blend_tool_active_ = false; blend_spine_pick_.reset(); blend_sources_.clear();
  gradient_tool_active_ = false;
  shape_builder_tool_active_ = false;
  shape_builder_plan_.reset(); shape_builder_selected_.clear();
  shape_builder_hovered_.reset(); shape_builder_gesture_active_ = false;
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  text_tool_active_ = false;
  node_tool_active_ = false;
  corner_tool_active_ = false;
  selected_path_component_.reset();
  pen_tool_active_ = editor_.paths.activate_pen().ok;
  pen_hover_view_ = mapFromGlobal(vecto::ui::TabletInput::cursor_position());
  pen_hover_document_revision_ = editor_.session.document().mutation_revision();
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Pen tool active. Click for corners, drag for handles, hover for a live segment preview, "
      "drag anchors or use Arrow keys to move, drag a segment to bend it, click a segment to "
      "insert without changing its shape, Control-click or Delete removes an anchor while "
      "preserving curvature, Backspace "
      "undoes the latest drawn point, and "
      "click the opposite endpoint to close."));
  update_overlays();
  changed_();
}

void ProductCanvas::activate_pencil_tool() {
  if (pencil_gesture_active_) cancel_pencil_stroke();
  knife_tool_active_ = false;
  blob_brush_tool_active_ = false;
  if (twirl_gesture_) { twirl_pointer({}, {}, 3); releaseMouse(); }
  twirl_resize_.reset();
  twirl_tool_active_ = false;
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  stroke_width_tool_active_ = false;
  if (stroke_width_drag_) cancel_stroke_width_drag();
  artistic_text_tool_active_ = false;
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  blend_tool_active_ = false; blend_spine_pick_.reset(); blend_sources_.clear();
  gradient_tool_active_ = false;
  shape_builder_tool_active_ = false;
  shape_builder_plan_.reset(); shape_builder_selected_.clear();
  shape_builder_hovered_.reset(); shape_builder_gesture_active_ = false;
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  pen_tool_active_ = false; pen_hover_view_.reset(); (void)editor_.paths.deactivate_pen();
  text_tool_active_ = false; node_tool_active_ = false; corner_tool_active_ = false;
  selected_path_component_.reset();
  pencil_tool_active_ = editor_.pencil.activate_pencil().ok;
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Pencil tool active. Stabilizer is enabled by default; turn it off for raw input. Choose Rope for deliberate corners or Window for flowing averaged strokes. Smoothness controls point density independently. Sculpt starts on a selected segment, trims its following tail, and continues the same path. Escape cancels the active stroke."));
  update_overlays(); changed_();
}

void ProductCanvas::activate_shape_builder_tool() {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  artistic_text_tool_active_ = false;
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  cancel_pencil_tool_state();
  blend_tool_active_ = false; blend_spine_pick_.reset(); blend_sources_.clear();
  gradient_tool_active_ = false;
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  pen_tool_active_ = false; pen_hover_view_.reset(); (void)editor_.paths.deactivate_pen();
  text_tool_active_ = false; node_tool_active_ = false;
  corner_tool_active_ = false;
  selected_path_component_.reset();
  shape_builder_tool_active_ = true;
  shape_builder_plan_.reset(); shape_builder_selected_.clear();
  shape_builder_hovered_.reset(); shape_builder_gesture_active_ = false;
  (void)ensure_shape_builder_plan();
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Shape Builder active. Paint enclosed regions, Alt removes paint, Shift-click adds sources, and click empty or right-click confirms."));
  update_overlays(); changed_();
}

void ProductCanvas::activate_gradient_tool() {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  artistic_text_tool_active_ = false;
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  cancel_pencil_tool_state();
  blend_tool_active_ = false; blend_spine_pick_.reset(); blend_sources_.clear();
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  shape_builder_tool_active_ = false;
  shape_builder_plan_.reset(); shape_builder_selected_.clear();
  shape_builder_hovered_.reset(); shape_builder_gesture_active_ = false;
  pen_tool_active_ = false; pen_hover_view_.reset(); (void)editor_.paths.deactivate_pen();
  text_tool_active_ = false; node_tool_active_ = false; corner_tool_active_ = false;
  selected_path_component_.reset();
  gradient_tool_active_ = true;
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Gradient tool active; drag across a fill to set its start and end points. SDF keeps the axis dormant."));
  update_overlays(); changed_();
}

void ProductCanvas::activate_blend_tool() {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  artistic_text_tool_active_ = false;
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  cancel_pencil_tool_state();
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  gradient_tool_active_ = false;
  shape_builder_tool_active_ = false;
  shape_builder_plan_.reset(); shape_builder_selected_.clear();
  shape_builder_hovered_.reset(); shape_builder_gesture_active_ = false;
  pen_tool_active_ = false; pen_hover_view_.reset(); (void)editor_.paths.deactivate_pen();
  text_tool_active_ = false; node_tool_active_ = false; corner_tool_active_ = false;
  selected_path_component_.reset();
  blend_spine_pick_.reset();
  blend_tool_active_ = true;
  blend_sources_.clear();
  const auto roots = editor_.session.document().hierarchy_roots(editor_.session.selection().ordered);
  if (roots.size() >= 2) {
    const auto result = editor_.creation.create_blend();
    if (result.ok) {
      blend_tool_active_ = false;
      status_changed_(QStringLiteral(
          "Created Blend generator · sources remain editable; Effectors can be assigned"));
      submit_scene(); changed_();
      return;
    }
    status_changed_(QString::fromStdString(result.message));
  } else if (roots.size() == 1) {
    const auto kind = editor_.session.document().node_kind(roots.front());
    if (kind && core::is_blend_source_kind(*kind))
      blend_sources_.push_back(roots.front());
    status_changed_(blend_sources_.empty()
        ? QStringLiteral("Blend tool active · click Source A, then Source B")
        : QStringLiteral("Blend Source A selected · click Source B"));
  } else {
    status_changed_(QStringLiteral("Blend tool active · click Source A, then Source B"));
  }
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Blend tool active; select two or more compatible geometry objects, or click Source A then Source B. Escape cancels."));
  update_overlays(); changed_();
}

void ProductCanvas::activate_blend_spine_pick(core::Uuid blend) {
  (void)editor_.point_tags.set_point_tag_editing(false);
  if (!editor_.session.document().find_blend(blend)) return;
  activate_move_tool();
  blend_tool_active_ = false;
  blend_sources_.clear();
  blend_spine_pick_ = std::move(blend);
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  status_changed_(QStringLiteral(
      "Blend spine picker active · click a path or parametric shape · Escape cancels"));
  update_overlays();
}

bool ProductCanvas::handle_blend_press(QPointF view) {
  const auto target = object_reference_at_global(mapToGlobal(view.toPoint()));
  if (!target) {
    status_changed_(QStringLiteral("Blend · click a geometry object"));
    return false;
  }
  const auto kind = editor_.session.document().node_kind(*target);
  const bool geometry_source = kind && core::is_blend_source_kind(*kind);
  if (!geometry_source) {
    status_changed_(QStringLiteral(
        "Blend · click a shape, text object, or group"));
    return false;
  }
  if (!blend_sources_.empty() && blend_sources_.front() == *target) {
    status_changed_(QStringLiteral("Blend · Source B must be a different object"));
    return false;
  }
  blend_sources_.push_back(*target);
  (void)editor_.session.set_selection(blend_sources_, *target);
  if (blend_sources_.size() == 1) {
    status_changed_(QStringLiteral("Blend Source A selected · click Source B"));
    submit_scene(); changed_();
    return true;
  }
  const auto result = editor_.creation.create_blend();
  if (!result.ok) {
    status_changed_(QString::fromStdString(result.message));
    blend_sources_.resize(1);
    (void)editor_.session.set_selection(blend_sources_, blend_sources_.front());
    submit_scene(); changed_();
    return false;
  }
  blend_tool_active_ = false;
  blend_sources_.clear();
  unsetCursor();
  status_changed_(QStringLiteral(
      "Created Blend generator · sources remain editable; Effectors can be assigned"));
  submit_scene(); changed_();
  return true;
}

void ProductCanvas::cancel_blend_tool() {
  if (!blend_tool_active_ && !blend_spine_pick_) return;
  blend_tool_active_ = false;
  blend_spine_pick_.reset();
  blend_sources_.clear();
  unsetCursor();
  status_changed_(QStringLiteral("Blend tool canceled"));
  update_overlays(); changed_();
}

void ProductCanvas::activate_move_tool(bool toggle) {
  const bool leaving_primitive_tool = primitive_tool_active() || pixel_selection_tool_active_ || fill_tool_active_;
  rig_chain_pick_.reset();
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  const bool leaving_artistic_text_tool = artistic_text_tool_active_;
  artistic_text_tool_active_ = false;
  const bool leaving_point_cloud_tool = point_cloud_tool_active_ || paint_field_tool_active_;
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  const bool leaving_text_tool = text_tool_active_;
  const bool leaving_blend_tool = blend_tool_active_ || blend_spine_pick_.has_value();
  const bool leaving_node_tool = node_tool_active_;
  const bool leaving_corner_tool = corner_tool_active_;
  const bool leaving_pen_tool = pen_tool_active_;
  const bool leaving_pencil_tool = pencil_tool_active_;
  const bool leaving_stroke_width_tool = stroke_width_tool_active_;
  const bool leaving_gradient_tool = gradient_tool_active_;
  const bool leaving_shape_builder = shape_builder_tool_active_;
  blend_tool_active_ = false; blend_spine_pick_.reset(); blend_sources_.clear();
  shape_builder_tool_active_ = false;
  shape_builder_plan_.reset(); shape_builder_selected_.clear();
  shape_builder_hovered_.reset(); shape_builder_gesture_active_ = false;
  gradient_tool_active_ = false;
  pen_tool_active_ = false;
  pen_hover_view_.reset();
  (void)editor_.paths.deactivate_pen();
  cancel_pencil_tool_state();
  node_tool_active_ = false;
  corner_tool_active_ = false;
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  text_tool_active_ = false;
  unsetCursor();
  if (toggle && !leaving_primitive_tool && !leaving_text_tool && !leaving_node_tool && !leaving_corner_tool &&
      !leaving_pen_tool && !leaving_pencil_tool &&
      !leaving_stroke_width_tool && !leaving_gradient_tool &&
      !leaving_shape_builder && !leaving_blend_tool &&
      !leaving_point_cloud_tool && !leaving_artistic_text_tool)
    (void)editor_.tools.activate_or_toggle_move_select();
  setFocus(Qt::ShortcutFocusReason);
  update_overlays();
  changed_();
}

bool ProductCanvas::knife_tool_active() const noexcept { return knife_tool_active_; }

double ProductCanvas::knife_width() const noexcept { return knife_width_; }

void ProductCanvas::set_knife_width(double width) noexcept { knife_width_ = std::clamp(width, 0.0, 1000000.0); }

bool ProductCanvas::point_cloud_tool_active() const noexcept {
return point_cloud_tool_active_;
}

const core::PointCloudBrushSettings& ProductCanvas::point_cloud_brush() const noexcept {
return point_cloud_brush_;
}

bool ProductCanvas::paint_field_tool_active() const noexcept { return paint_field_tool_active_; }

bool ProductCanvas::primitive_tool_active() const noexcept { return primitive_tool_kind_.has_value(); }

bool ProductCanvas::primitive_draw_active() const noexcept { return primitive_press_view_.has_value(); }

bool ProductCanvas::text_tool_active() const noexcept { return text_tool_active_; }

bool ProductCanvas::artistic_text_tool_active() const noexcept {
return artistic_text_tool_active_;
}

bool ProductCanvas::artistic_text_handle_drag_active() const noexcept {
return artistic_text_handle_drag_.has_value();
}

bool ProductCanvas::artistic_text_handle_highlighted(bool start) const noexcept {
return artistic_text_object_hovered_ ||
(artistic_text_hovered_handle_ && *artistic_text_hovered_handle_ == start);
}

core::ActionResult ProductCanvas::finish_text_edit_for_external_action() {
  if (!editor_.session.text_edit()) return {true, {}};
  const auto result = editor_.text.commit_text_edit();
  if (result.ok) {
    text_editor_->hide();
    submit_scene_and_overlays();
    changed_();
  }
  return result;
}

bool ProductCanvas::node_tool_active() const noexcept { return node_tool_active_; }

bool ProductCanvas::corner_tool_active() const noexcept { return corner_tool_active_; }

bool ProductCanvas::pen_tool_active() const noexcept { return pen_tool_active_; }

bool ProductCanvas::pencil_tool_active() const noexcept { return pencil_tool_active_; }

bool ProductCanvas::stroke_width_tool_active() const noexcept {
return stroke_width_tool_active_;
}

bool ProductCanvas::gradient_tool_active() const noexcept { return gradient_tool_active_; }

bool ProductCanvas::move_tool_active() const noexcept {
  return !text_tool_active_ && !artistic_text_tool_active_ && !node_tool_active_ && !corner_tool_active_ &&
         !pen_tool_active_ && !pencil_tool_active_ && !knife_tool_active_ && !blob_brush_tool_active_ &&
         !twirl_tool_active_ && !stroke_width_tool_active_ && !gradient_tool_active_ && !shape_builder_tool_active_ &&
         !paint_field_tool_active_ && !fill_tool_active_ &&
         !pixel_selection_tool_active_ && !point_cloud_tool_active_ && !primitive_tool_active();
}

bool ProductCanvas::blend_tool_active() const noexcept { return blend_tool_active_; }

}  // namespace vecto::ui::windows
