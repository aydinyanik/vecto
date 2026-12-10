#include "product_canvas.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/material_mesh_queries.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/application/color_exposure.hpp"
#include "color_key_sliders.hpp"
#include "paint_color_sets.hpp"

#include <QtGui/QGuiApplication>

namespace vecto::ui::windows {
std::optional<ProductCanvas::FreeformContext> ProductCanvas::freeform_context() const {
  if (camera_navigation_mode_ != CameraNavigationMode::edit || editor_.session.text_edit() ||
      (!gradient_tool_active_ && editor_.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets) ||
      (!gradient_tool_active_ && (effect_handle_layout().count != 0 || effect_handle_layout().transform_box)) ||
      pen_tool_active_ || pencil_tool_active_ || node_tool_active_ || corner_tool_active_ ||
      shape_builder_tool_active_ || paint_field_tool_active_ || primitive_tool_kind_ || move_shortcut_held_) return {};
  if (!gradient_tool_active_ && editor_.session.selection().primary &&
      editor_.session.document().find_primitive(*editor_.session.selection().primary)) return {};
  const auto target = selected_gradient_target();
  if (!target || target->stroke || target->type != core::FillMaterialType::freeform_gradient) return {};
  for (const auto& draw : editor_.frame.scene().items) {
    if (draw.owner != target->draw_owner) continue;
    auto canvas_target = *target;
    if (canvas_target.plane_mapping) {
      const auto original_inverse = core::inverse(canvas_target.mapping_world);
      if (!original_inverse) return {};
      canvas_target.plane_mapping = core::compose(*canvas_target.plane_mapping,
          core::projective(core::compose(*original_inverse, draw.world_matrix)));
    }
    canvas_target.mapping_world = draw.world_matrix;
    const auto find = [&](const auto& entries) -> std::optional<FreeformContext> {
      for (const auto& entry : entries) if (entry.entry == target->selection.entry)
        return FreeformContext{canvas_target, entry.material, entry.material_mesh};
      return {};
    };
    if (auto result = find(draw.appearance_program)) return result;
    for (const auto& style : draw.style_program) if (auto result = find(style.entries)) return result;
  }
  return {};
}

std::optional<core::Point> ProductCanvas::freeform_point_world(const FreeformContext& context, core::Point uv) const {
  const auto inverse = core::inverse(context.material.mapping_transform);
  if (!inverse) return {};
  uv = core::transform_point(*inverse, uv);
  const auto bounds = context.target.mapping_bounds;
  core::Point local{bounds.x + uv.x * bounds.width, bounds.y + (1.0 - uv.y) * bounds.height};
  if (context.mesh) {
    const auto mapped = core::material_mesh_point(*context.mesh, local);
    if (!mapped) return {};
    local = *mapped;
  }
  if (context.target.plane_mapping) return context.target.plane_mapping->map(local);
  return core::transform_point(context.target.mapping_world, local);
}

std::optional<core::Point> ProductCanvas::freeform_point_uv(const FreeformContext& context, QPointF view) const {
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  std::optional<core::Point> local;
  if (context.target.plane_mapping) {
    if (const auto inverse = context.target.plane_mapping->inverted()) local = inverse->map(world);
  } else if (const auto inverse = core::inverse(context.target.mapping_world)) local = core::transform_point(*inverse, world);
  if (!local) return {};
  if (context.mesh) local = core::material_mesh_point(*context.mesh, *local, true);
  if (!local) return {};
  const auto bounds = context.target.mapping_bounds;
  const core::Point uv{bounds.width == 0.0 ? .5 : (local->x - bounds.x) / bounds.width,
      bounds.height == 0.0 ? .5 : 1.0 - (local->y - bounds.y) / bounds.height};
  const auto result = core::transform_point(context.material.mapping_transform, uv);
  if (!std::isfinite(result.x) || !std::isfinite(result.y)) return {};
  return result;
}

core::Uuid ProductCanvas::freeform_point_hit(const FreeformContext& context, QPointF view) const {
  for (auto point = context.material.freeform_points.rbegin(); point != context.material.freeform_points.rend(); ++point)
    if (const auto world = freeform_point_world(context, point->uv)) {
      const auto position = current_projection().world_to_view(*world);
      if (std::hypot(position.x - view.x(), position.y - view.y()) <= 10.0) return point->id;
    }
  return {};
}

std::vector<core::FreeformGradientPoint> ProductCanvas::freeform_selected_points(const FreeformContext& context) const {
  const auto& ids = editor_.appearance.selected_freeform_points(context.target.selection);
  auto points = context.material.freeform_points;
  std::erase_if(points, [&](const auto& point) { return std::ranges::find(ids, point.id) == ids.end(); });
  return points;
}

bool ProductCanvas::append_freeform_overlay(renderer::CanvasOverlay& overlay) const {
  const auto context = freeform_context();
  if (!context) return false;
  const auto& ids = editor_.appearance.selected_freeform_points(context->target.selection);
  for (const auto& point : context->material.freeform_points)
    if (const auto world = freeform_point_world(*context, point.uv)) {
      auto color = point.color; color.alpha *= point.opacity;
      overlay.freeform_gradient_points.push_back({point.id, *world, color,
          std::ranges::find(ids, point.id) != ids.end()});
    }
  return true;
}

bool ProductCanvas::begin_freeform_pointer(QPointF view, Qt::KeyboardModifiers modifiers) {
  if (freeform_gesture_) return true;
  const auto context = freeform_context();
  if (!context) return false;
  const auto hit = freeform_point_hit(*context, view);
  if (hit.text().empty()) {
    if (!gradient_tool_active_) return false;
    const auto uv = freeform_point_uv(*context, view);
    if (!uv || uv->x < 0.0 || uv->x > 1.0 || uv->y < 0.0 || uv->y > 1.0) return false;
    const auto rgba = core::sample_fill_material(context->material, *uv, {});
    const double alpha = rgba.alpha;
    const core::Color color{alpha > 0.0 ? rgba.red / alpha : 0.0,
        alpha > 0.0 ? rgba.green / alpha : 0.0, alpha > 0.0 ? rgba.blue / alpha : 0.0, alpha,
        core::ColorSpace::linear_srgb};
    const auto result = editor_.appearance.add_freeform_gradient_point(context->target.selection, *uv, color);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    submit_scene_and_overlays(); changed_(); return true;
  }
  const auto previous = editor_.appearance.selected_freeform_points(context->target.selection);
  auto selected = previous;
  const auto found = std::ranges::find(selected, hit);
  if (modifiers.testFlag(Qt::ShiftModifier)) {
    if (found == selected.end()) selected.push_back(hit); else selected.erase(found);
  } else if (found == selected.end()) selected = {hit};
  editor_.appearance.select_freeform_points(context->target.selection, std::move(selected));
  FreeformGesture gesture;
  gesture.context = *context; gesture.points = freeform_selected_points(*context);
  gesture.previous_selection = previous; gesture.hit = hit; gesture.anchor = view;
  gesture.anchor_uv = freeform_point_uv(*context, view).value_or(core::Point{.5, .5});
  gesture.clone = modifiers.testFlag(Qt::AltModifier);
  gesture.open_picker = !modifiers.testFlag(Qt::ShiftModifier);
  gesture.selection_generation = editor_.session.selection_intent_generation(); gesture.session = editor_.session.document_session_generation();
  gesture.modifiers = modifiers;
  grabMouse(); freeform_gesture_ = std::move(gesture); freeform_updates_.begin_gesture();
  submit_scene_and_overlays(); changed_(); return true;
}

void ProductCanvas::update_freeform_gesture(QPointF view) {
  if (!freeform_gesture_) return;
  if (freeform_gesture_->session != editor_.session.document_session_generation() ||
      freeform_gesture_->selection_generation != editor_.session.selection_intent_generation()) {
    finish_freeform_gesture(view, true); return;
  }
  if (freeform_gesture_->color) { update_freeform_color(view); return; }
  auto& gesture = *freeform_gesture_;
  if (!gesture.moved && (view - gesture.anchor).manhattanLength() < QApplication::startDragDistance()) return;
  if (!gesture.transaction) {
    if (gesture.points.empty()) return;
    const auto result = editor_.session.begin_transaction(gesture.clone ? "Clone Gradient Point" : "Move Gradient Points");
    if (!result.ok) { failed_(QString::fromStdString(result.message)); finish_freeform_gesture(view, true); return; }
    gesture.transaction = true;
    if (gesture.clone) {
      const auto cloned = editor_.appearance.clone_freeform_gradient_point(gesture.context.target.selection, gesture.hit);
      if (!cloned.ok) { failed_(QString::fromStdString(cloned.message)); finish_freeform_gesture(view, true); return; }
      const auto current = freeform_context();
      if (!current) { finish_freeform_gesture(view, true); return; }
      gesture.points = freeform_selected_points(*current);
    }
  }
  gesture.moved = true;
  const auto uv = freeform_point_uv(gesture.context, view);
  if (!uv) { failed_(QStringLiteral("This material map cannot be inverted here. Edit rest U/V in Attributes."));
    finish_freeform_gesture(view, true); return; }
  double dx = uv->x - gesture.anchor_uv.x, dy = uv->y - gesture.anchor_uv.y;
  for (const auto& point : gesture.points) {
    dx = std::clamp(dx, -point.uv.x, 1.0 - point.uv.x);
    dy = std::clamp(dy, -point.uv.y, 1.0 - point.uv.y);
  }
  auto values = gesture.points;
  for (auto& point : values) { point.uv.x += dx; point.uv.y += dy; }
  const auto result = editor_.appearance.edit_freeform_gradient_points(gesture.context.target.selection, values, "uv");
  if (!result.ok) { failed_(QString::fromStdString(result.message)); finish_freeform_gesture(view, true); return; }
  submit_scene_and_overlays();
}

void ProductCanvas::finish_freeform_gesture(QPointF view, bool cancel, bool notify) {
  if (!freeform_gesture_) return;
  if (!cancel && freeform_gesture_->sampling) {
    freeform_gesture_->finish_after_sample = true;
    if (!freeform_gesture_->finishing && freeform_sampler_) {
      freeform_gesture_->finishing = true;
      freeform_sampler_->sample();
      freeform_sampler_->finish([alive = QPointer<ProductCanvas>(this)](bool ok) { if (alive) alive->freeform_sample_finished(ok); });
    }
    return;
  }
  if (cancel) freeform_updates_.discard(); else freeform_updates_.flush(view);
  if (!freeform_gesture_) return;
  auto gesture = std::move(*freeform_gesture_); freeform_gesture_.reset();
  if (freeform_sampler_) freeform_sampler_->release();
  // A finished color edit leaves the sliders up to drag; a cancelled one removes them.
  const bool keep_sliders = !cancel && gesture.color && !gesture.color_slots.empty();
  const auto keep = [&] {
    if (!keep_sliders) return;
    const auto& reference = gesture.color_slots.front();
    const auto current = gesture.brush_color ? paint_field_brush().color
        : application::color_edit_value(editor_.session.displayed_document(), reference.address).value_or(reference.color);
    persist_color_key_sliders(current, reference.remembered_hue ? *reference.remembered_hue : reference.hue);
  };
  if (freeform_hud_ && !keep_sliders) freeform_hud_->hide();
  if (mouseGrabber() == this) releaseMouse();
  if (keyboardGrabber() == this) releaseKeyboard();
  if (gesture.previous_cursor) setCursor(*gesture.previous_cursor); else unsetCursor();
  freeform_cursor_rgb_.reset();
  if (gesture.transaction) (void)(cancel ? editor_.session.cancel_transaction() : editor_.session.commit_transaction());
  if (gesture.brush_color) {
    auto brush = paint_field_brush();
    if (cancel) {
      brush.color = gesture.original_color;
      brush.swatch = gesture.original_swatch;
      set_paint_field_brush_in_place(brush);
      return;
    }
    // Color Sets (docs/features/color-sets.md): Shift adds the result and keeps the
    // original; a screen sample becomes the loose color.
    const bool add = gesture.add_to_set || QGuiApplication::queryKeyboardModifiers().testFlag(Qt::ShiftModifier);
    if (add) {
      const auto message = add_paint_color_set_variant({gesture.original_color, gesture.original_swatch}, brush);
      if (!message.isEmpty()) failed_(message);
    } else if (gesture.sampled) {
      sample_paint_color_set_to_loose({gesture.original_color, gesture.original_swatch}, brush);
    }
    keep();
    return;
  }
  if (cancel && !gesture.selection_colors) editor_.appearance.select_freeform_points(gesture.context.target.selection, gesture.previous_selection);
  if (notify) { submit_scene_and_overlays(); changed_(); }
  keep();
  if (!cancel && !gesture.color && !gesture.moved && gesture.open_picker) open_freeform_picker(view);
}

void ProductCanvas::retire_freeform_editing(bool notify) {
  finish_freeform_gesture({}, true, notify);
  const bool editing = std::exchange(freeform_picker_editing_, false);
  if (editing) (void)editor_.session.cancel_transaction();
  if (freeform_picker_) freeform_picker_->cancelEditing();
  freeform_picker_target_.reset(); freeform_picker_exposure_.clear();
  if (editing && notify) { submit_scene_and_overlays(); changed_(); }
}
}
