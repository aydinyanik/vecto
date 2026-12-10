#include "product_canvas.hpp"
#include "canvas_separation_preview.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/paint_brush_dabs.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "../system_cursor.hpp"
#include "../../renderer/skia_paint_mix_gpu.hpp"

namespace vecto::ui::windows {

void ProductCanvas::configure_point_cloud_flow_timer() {
  // Brush-outline hover redraws once the GUI turn is idle; presentation paces
  // them. A 16 ms delay here added a whole frame and halved the outline rate.
  point_cloud_hover_timer_.setSingleShot(true);
  point_cloud_hover_timer_.setInterval(0);
  connect(&point_cloud_hover_timer_, &QTimer::timeout, this, [this] {
    // A mixing brush or Smudge over a Paint Layer: ready the GPU mixer before the
    // first stroke, which otherwise runs on the CPU and falls far behind the pen.
    if (paint_field_tool_active_ && !paint_field_gesture_ && paint_layer_selected() &&
        (core::paint_brush_mixes(editor_.pencil.drawing_brush()) || paint_layer_base_mode() == core::PaintStrokeMode::smudge))
      renderer::paint_mix_gpu()->prepare();
    if ((point_cloud_tool_active_ && !point_cloud_gesture_) || (paint_field_tool_active_ && !paint_field_gesture_) ||
        (blob_brush_tool_active_ && !pencil_gesture_active_) || (twirl_tool_active_ && !twirl_gesture_)) submit_scene(nullptr, false);
  });
  point_cloud_flow_timer_.setTimerType(Qt::PreciseTimer);
  point_cloud_flow_timer_.setInterval(16);
  connect(&point_cloud_flow_timer_, &QTimer::timeout, this, [this] {
    if (!point_cloud_gesture_ || !pointer_view_ ||
        point_cloud_gesture_->radius_adjustment) return;
    const auto mode = point_cloud_gesture_->settings.mode;
    if (mode == core::PointCloudBrushMode::spray ||
        mode == core::PointCloudBrushMode::erase ||
        mode == core::PointCloudBrushMode::relax ||
        mode == core::PointCloudBrushMode::value)
      update_point_cloud_stroke(*pointer_view_, true);
  });
}

void ProductCanvas::offer_point_cloud_pointer(QPointF view) {
  if (!point_cloud_gesture_) return;
  if (point_cloud_gesture_->radius_adjustment) {
    point_cloud_updates_.offer(view);
    return;
  }
  const auto mode = point_cloud_gesture_->settings.mode;
  if (mode != core::PointCloudBrushMode::spray &&
      mode != core::PointCloudBrushMode::erase &&
      mode != core::PointCloudBrushMode::relax &&
      mode != core::PointCloudBrushMode::value)
    point_cloud_updates_.offer(view);
}

std::vector<core::Uuid> ProductCanvas::point_cloud_hits(QPointF view) const {
  std::vector<core::Uuid> result;
  const auto projection = current_projection();
  const auto order = editor_.session.document().visible_order();
  for (auto node = order.rbegin(); node != order.rend(); ++node) {
    const auto* cloud = editor_.session.document().point_source(*node);
    const auto world = cloud ? editor_.session.document().world_matrix(*node) : std::nullopt;
    if (!cloud || !world || !cloud->enabled ||
        !canvas_visible(editor_.session.document(), *node) ||
        editor_.session.document().effective_lock(*node, core::LockScope::selection))
      continue;
    const double radius = std::max(4.0, cloud->display_size * 0.5 + 3.0);
    const auto output = editor_.frame.scene().point_sources.find(*node);
    if (output == editor_.frame.scene().point_sources.end()) continue;
    const auto* manual = editor_.session.document().find_point_cloud(*node);
    const auto& points = manual && point_cloud_tool_active_ ? manual->points : output->second->points;
    if (std::ranges::any_of(points, [&](const auto& point) {
          const auto mapped = core::perspective_local_to_world(editor_.session.displayed_document(), *node, point.position);
          if (!mapped) return false;
          const auto projected = projection.world_to_view(*mapped);
          return std::hypot(projected.x - view.x(), projected.y - view.y()) <= radius;
        }))
      result.push_back(*node);
  }
  return result;
}

void ProductCanvas::include_point_cloud_move_bounds(
    const std::vector<core::Uuid>& roots, core::Rect& bounds,
    bool& has_bounds) const {
  for (const auto& root : roots) {
    const auto* cloud = editor_.session.document().point_source(root);
    const auto world = cloud ? editor_.session.document().world_matrix(root) : std::nullopt;
    if (!cloud || !world) continue;
    const auto output = editor_.frame.scene().point_sources.find(root);
    if (output == editor_.frame.scene().point_sources.end()) continue;
    for (const auto& point : output->second->points) {
      const auto position = core::transform_point(*world, point.position);
      const core::Rect point_bounds{position.x - 0.5, position.y - 0.5, 1.0, 1.0};
      bounds = has_bounds ? core::united(bounds, point_bounds) : point_bounds;
      has_bounds = true;
    }
  }
}

void ProductCanvas::set_point_cloud_brush(
    core::PointCloudBrushSettings settings) {
  settings.radius = std::clamp(settings.radius, 1.0, 1000.0);
  settings.density = std::clamp(settings.density, 0.0, 1000.0);
  settings.spacing = std::clamp(settings.spacing, 0.5, 1000.0);
  settings.strength = std::clamp(settings.strength, 0.0, 1.0);
  settings.flow = std::clamp(settings.flow, 0.0, 1.0);
  settings.randomness = std::clamp(settings.randomness, 0.0, 1.0);
  settings.rotation = std::clamp(settings.rotation, -360.0, 360.0);
  settings.value = std::clamp(settings.value, 0.0, 1.0);
  settings.value_randomness = std::clamp(settings.value_randomness, 0.0, 1.0);
  const bool cursor_changed = settings.mode != point_cloud_brush_.mode ||
      settings.radius != point_cloud_brush_.radius;
  point_cloud_brush_ = settings;
  if (point_cloud_tool_active_ && cursor_changed) submit_scene();
  // Brush preferences do not change the document or its evaluated geometry.
  if (point_cloud_brush_changed) point_cloud_brush_changed();
}

void ProductCanvas::activate_point_cloud_tool() {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  artistic_text_tool_active_ = false;
  if (!editor_.session.selection().primary || editor_.session.selection().ordered.size() != 1 ||
      !editor_.session.document().find_point_cloud(*editor_.session.selection().primary)) {
    status_changed_(QStringLiteral("Select one Point Cloud to paint"));
    return;
  }
  cancel_pencil_tool_state();
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  blend_tool_active_ = false; blend_spine_pick_.reset(); blend_sources_.clear();
  gradient_tool_active_ = false;
  shape_builder_tool_active_ = false; shape_builder_plan_.reset();
  shape_builder_selected_.clear(); shape_builder_hovered_.reset();
  shape_builder_gesture_active_ = false;
  pen_tool_active_ = false; pen_hover_view_.reset(); (void)editor_.paths.deactivate_pen();
  text_tool_active_ = false; node_tool_active_ = false; corner_tool_active_ = false;
  paint_field_tool_active_ = false;
  point_cloud_tool_active_ = true;
  const QPoint hover = mapFromGlobal(vecto::ui::TabletInput::cursor_position());
  if (rect().contains(hover)) pointer_view_ = QPointF(hover);
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  status_changed_(QStringLiteral(
      "Point Cloud · Shift Relax · Ctrl Erase · Alt-drag adjusts radius"));
  submit_scene_and_overlays(); changed_();
}

bool ProductCanvas::begin_point_cloud_stroke(
    QPointF view, Qt::KeyboardModifiers modifiers) {
  if (!editor_.session.selection().primary || editor_.session.selection().ordered.size() != 1)
    return false;
  const auto id = *editor_.session.selection().primary;
  const auto* cloud = editor_.session.document().find_point_cloud(id);
  const auto world = editor_.session.document().world_matrix(id);
  if (!cloud || !world || !cloud->enabled ||
      !canvas_visible(editor_.session.document(), id) ||
      editor_.session.document().effective_lock(id, core::LockScope::transform))
    return false;
  const auto inverse = core::inverse(*world);
  if (!inverse) return false;

  PointCloudGesture gesture;
  gesture.baseline = *cloud;
  gesture.preview_points = cloud->points;
  gesture.inverse_world = *inverse;
  if (const auto plane = core::perspective_ancestor(editor_.session.displayed_document(), id, core::PerspectiveRole::plane)) {
    if (!editor_.perspective.perspective_plane_available(*plane)) return false;
    const auto mapping = core::perspective_object_mapping(editor_.session.displayed_document(), id);
    gesture.perspective_inverse = mapping ? mapping->inverted() : std::nullopt;
    if (!gesture.perspective_inverse) return false;
    snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  }
  gesture.settings = point_cloud_brush_;
  gesture.settings.mode = core::point_cloud_brush_mode_for_modifiers(
      gesture.settings.mode, modifiers.testFlag(Qt::ShiftModifier),
      modifiers.testFlag(Qt::ControlModifier));
  if (gesture.settings.mode == core::PointCloudBrushMode::place ||
      gesture.settings.mode == core::PointCloudBrushMode::spray)
    gesture.stroke_cache.reset(cloud->points,
        std::max(0.5, gesture.settings.spacing * 0.25));
  gesture.press_view = view;
  gesture.start_radius = point_cloud_brush_.radius;
  gesture.radius_adjustment = modifiers.testFlag(Qt::AltModifier);
  const auto projection = current_projection();
  const auto world_a = projection.view_to_world({view.x(), view.y()});
  const auto world_b = projection.view_to_world({view.x() + 1.0, view.y()});
  const auto local_a = gesture.perspective_inverse ? gesture.perspective_inverse->map(world_a).value_or(core::Point{}) : core::transform_point(*inverse, world_a);
  const auto local_b = gesture.perspective_inverse ? gesture.perspective_inverse->map(world_b).value_or(local_a) : core::transform_point(*inverse, world_b);
  gesture.local_units_per_screen_pixel = std::max(1.0e-9,
      std::hypot(local_b.x - local_a.x, local_b.y - local_a.y));
  point_cloud_updates_.begin_gesture();
  if (gesture.radius_adjustment) {
    point_cloud_gesture_ = std::move(gesture);
    submit_scene();
    return true;
  }

  gesture.generated_ids.push_back(core::make_uuid_v7());
  gesture.seed = point_cloud_gesture_seed(gesture.generated_ids.front());
  if (!editor_.session.begin_transaction(
          point_cloud_brush_label(gesture.settings.mode).toStdString()).ok)
    return false;
  point_cloud_gesture_ = std::move(gesture);
  point_cloud_flow_timer_.start();
  update_point_cloud_stroke(view);
  return true;
}

void ProductCanvas::update_point_cloud_stroke(
    QPointF view, bool force_sample) {
  if (!point_cloud_gesture_) return;
  auto& gesture = *point_cloud_gesture_;
  if (gesture.radius_adjustment) {
    auto settings = point_cloud_brush_;
    settings.radius = core::point_cloud_radius_from_horizontal_drag(
        gesture.start_radius, view.x() - gesture.press_view.x(),
        gesture.local_units_per_screen_pixel);
    set_point_cloud_brush(settings);
    return;
  }
  auto world = current_projection().view_to_world({view.x(), view.y()});
  if (gesture.perspective_inverse && snap_preferences_.enabled && gesture.settings.mode == core::PointCloudBrushMode::place) {
    core::SnapQuery query; query.moving_world = world;
    query.excluded_sources = {gesture.baseline.id}; query.world_to_view_scale = current_projection().scale;
    query.toolkit_scale = devicePixelRatioF(); query.grid_size = snap_preferences_.grid_size;
    query.enabled_classes = core::enabled_snap_classes(snap_preferences_);
    active_snap_ = perspective_snap(query);
    if (active_snap_) world = active_snap_->snapped_world;
  }
  const auto mapped = gesture.perspective_inverse ? gesture.perspective_inverse->map(world) :
      std::optional{core::transform_point(gesture.inverse_world, world)};
  if (!mapped) return;
  const auto local = *mapped;
  const bool first_sample = gesture.stroke.empty();
  if (!first_sample && !force_sample &&
      std::hypot(local.x - gesture.stroke.back().x,
                 local.y - gesture.stroke.back().y) <= 1.0e-6)
    return;
  const auto previous = first_sample ? local : gesture.stroke.back();
  gesture.stroke.push_back(local);

  const bool whole_gesture =
      gesture.settings.mode == core::PointCloudBrushMode::grab ||
      gesture.settings.mode == core::PointCloudBrushMode::draw;
  std::array<core::Point, 2> segment{previous, local};
  std::span<const core::Point> samples = first_sample
      ? std::span<const core::Point>{segment.data(), 1}
      : std::span<const core::Point>{segment};
  std::span<const core::PointCloudPoint> source = gesture.preview_points;
  if (whole_gesture) {
    samples = std::span<const core::Point>{gesture.stroke};
    source = gesture.baseline.points;
  }
  const std::size_t source_size = source.size();
  const std::size_t id_offset = whole_gesture ? 0 : gesture.generated_ordinal;
  const auto sample_seed = (whole_gesture ||
      gesture.settings.mode == core::PointCloudBrushMode::value) ? gesture.seed :
      static_cast<std::int32_t>(static_cast<std::uint32_t>(gesture.seed) +
          static_cast<std::uint32_t>(gesture.applied_samples * 0x9e3779b1U));
  const auto id_factory = [&](std::size_t index) {
    const auto ordinal = id_offset + index;
    while (gesture.generated_ids.size() <= ordinal)
      gesture.generated_ids.push_back(core::make_uuid_v7());
    return gesture.generated_ids[ordinal];
  };
  auto points = whole_gesture
      ? core::apply_point_cloud_stroke(
          source, samples, gesture.settings, sample_seed, id_factory)
      : core::apply_point_cloud_stroke_owned(
          std::move(gesture.preview_points), samples, gesture.settings,
          sample_seed, id_factory,
          (gesture.settings.mode == core::PointCloudBrushMode::place ||
           gesture.settings.mode == core::PointCloudBrushMode::spray)
              ? &gesture.stroke_cache : nullptr);
  ++gesture.applied_samples;
  if (!points) {
    failed_(QStringLiteral("Point Cloud stroke could not be evaluated"));
    cancel_point_cloud_stroke();
    return;
  }
  if (!whole_gesture && points->size() > source_size)
    gesture.generated_ordinal += points->size() - source_size;
  const bool size_sensitive_mode = gesture.settings.mode ==
          core::PointCloudBrushMode::place ||
      gesture.settings.mode == core::PointCloudBrushMode::spray ||
      gesture.settings.mode == core::PointCloudBrushMode::erase;
  const bool changed = whole_gesture
      ? *points != gesture.preview_points
      : !size_sensitive_mode || points->size() != source_size;
  gesture.preview_points = std::move(*points);
  if (!changed) return;
  ++gesture.preview_generation;
  submit_scene();
}

void ProductCanvas::finish_point_cloud_stroke(QPointF view) {
  if (!point_cloud_gesture_) return;
  if (point_cloud_gesture_->radius_adjustment) {
    point_cloud_flow_timer_.stop();
    update_point_cloud_stroke(view);
    point_cloud_updates_.discard();
    point_cloud_gesture_.reset();
    submit_scene();
    return;
  }
  point_cloud_flow_timer_.stop();
  update_point_cloud_stroke(view);
  point_cloud_updates_.discard();
  const auto id = point_cloud_gesture_->baseline.id;
  auto points = std::move(point_cloud_gesture_->preview_points);
  point_cloud_gesture_.reset();
  auto result = editor_.properties.stream_point_cloud_points(id, std::move(points));
  // The paint preview reads authored points, but other tools read the published
  // point source. Publish the committed stroke even without a Cloner/Effector.
  if (result.ok) result = editor_.session.commit_transaction();
  else (void)editor_.session.cancel_transaction();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  submit_scene_and_overlays(); changed_();
}

void ProductCanvas::cancel_point_cloud_stroke() {
  if (!point_cloud_gesture_) return;
  point_cloud_flow_timer_.stop();
  point_cloud_updates_.discard();
  const bool radius = point_cloud_gesture_->radius_adjustment;
  const double original_radius = point_cloud_gesture_->start_radius;
  point_cloud_gesture_.reset();
  if (radius) point_cloud_brush_.radius = original_radius;
  else if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  submit_scene_and_overlays(); changed_();
}

void ProductCanvas::leaveEvent(QEvent* event) {
  QWidget::leaveEvent(event);
  if (separation_preview_) separation_preview_->set_cursor(std::nullopt);
  // An active primitive drag grabs the mouse; X11 grab crossings must not drop its pointer.
  if (move_shortcut_held_ || move_shortcut_drag_ || primitive_press_view_) return;
  cryptomatte_pick_cancel();
  const bool had_pen_preview = pen_hover_view_.has_value();
  pen_hover_view_.reset();
  pointer_view_.reset();
  active_snap_.reset();
  hovered_path_component_.reset();
  if (active_handle_ || artistic_text_handle_drag_) return;
  artistic_text_hovered_handle_.reset();
  artistic_text_object_hovered_ = false;
  if (hovered_handle_) hovered_handle_.reset();
  if (hovered_material_gradient_handle_) hovered_material_gradient_handle_.reset();
  if (hovered_rig_point_) { hovered_rig_point_.reset(); submit_scene(); }
  if (shape_builder_tool_active_) {
    clear_shape_builder_hover();
    setCursor(system_cursor(Qt::CrossCursor));
  } else if (pen_tool_active_ || pencil_tool_active_ || corner_tool_active_ ||
             gradient_tool_active_ || blend_tool_active_ || blend_spine_pick_ ||
             point_cloud_tool_active_ || paint_field_tool_active_ || primitive_tool_kind_) {
    setCursor(system_cursor(Qt::CrossCursor));
  } else {
    unsetCursor();
  }
  if (had_pen_preview || current_renderer_overlay() != last_submitted_overlay_)
    submit_scene();
}

void ProductCanvas::activate_primitive_tool(core::NodeKind kind) {
  activate_move_tool(false);
  primitive_tool_kind_ = kind;
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Shape tool active. Drag to size; Shift constrains; Alt draws from center; Escape cancels."));
  update_overlays();
  changed_();
}

void ProductCanvas::deactivate_primitive_tool() {
  selection_transform_.cancel();
  zoom_gesture_.cancel();
  rotate_gesture_.cancel();
  dimension_tool_.reset();
  deactivate_pixel_selection_tool();
  deactivate_fill_tool();
  cancel_primitive_draw();
  primitive_tool_kind_.reset();
}

core::Point ProductCanvas::snap_primitive_world(QPointF view) {
  auto world = current_projection().view_to_world({view.x(), view.y()});
  const auto owner = primitive_press_view_ ? editor_.session.selection().primary : std::nullopt;
  std::optional<core::Point> direction;
  if (owner && primitive_modifiers_.testFlag(Qt::ShiftModifier)) {
    const auto parent = editor_.perspective.drawing_parent_world();
    if (parent) {
      const auto start = editor_.perspective.drawing_local_point(primitive_start_world_);
      const auto end = editor_.perspective.drawing_local_point(world);
      if (start && end) {
        const auto constrained = editor_.perspective.drawing_source_to_world(core::transform_point(*parent,
            core::constrained_primitive_endpoint(*start, *end, *primitive_tool_kind_ == core::NodeKind::line)));
        if (!constrained) return world;
        world = *constrained;
        direction = core::Point{world.x - primitive_start_world_.x, world.y - primitive_start_world_.y};
      }
    }
  }
  // Creation's Alt gesture changes its anchor; positional snapping stays available.
  auto snapped = snap_handle_world(world, Qt::NoModifier, owner, std::nullopt, direction);
  if (direction && active_snap_) {
    const auto target = active_snap_->target_class;
    if (target == core::SnapClass::object_bound || target == core::SnapClass::artboard ||
        target == core::SnapClass::guide || target == core::SnapClass::text_baseline) {
      // Axis targets capture an intersection with the constrained ray, rather
      // than independently changing one dimension of a square or angled line.
      std::optional<double> factor;
      if (std::abs(snapped.y - world.y) < 1e-9 && std::abs(direction->x) > 1e-9)
        factor = (snapped.x - primitive_start_world_.x) / direction->x;
      else if (std::abs(snapped.x - world.x) < 1e-9 && std::abs(direction->y) > 1e-9)
        factor = (snapped.y - primitive_start_world_.y) / direction->y;
      if (factor) {
        const core::Point intersection{primitive_start_world_.x + direction->x * *factor,
                                       primitive_start_world_.y + direction->y * *factor};
        const double distance = std::hypot(intersection.x - world.x, intersection.y - world.y) *
            current_projection().scale;
        if (distance <= core::kSnapToleranceLogicalPixels) {
          snapped = active_snap_->snapped_world = active_snap_->snapped_local = intersection;
          active_snap_->distance_view_pixels = distance;
          for (auto& overlay : active_snap_->overlays)
            if (overlay.kind == core::SnapOverlayPrimitive::Kind::point) overlay.first = intersection;
        }
      }
    }
    const core::Point delta{snapped.x - primitive_start_world_.x, snapped.y - primitive_start_world_.y};
    const double length = std::hypot(direction->x, direction->y);
    // A capture must lie on the constrained ray. Otherwise its feedback would
    // advertise a point that authored square/angle sizing cannot actually reach.
    if (length < 1e-9 || std::abs(delta.x * direction->y - delta.y * direction->x) > 1e-7 * length ||
        delta.x * direction->x + delta.y * direction->y < 0) {
      active_snap_.reset();
      return world;
    }
  }
  return snapped;
}

void ProductCanvas::begin_primitive_draw(QPointF view, Qt::KeyboardModifiers modifiers) {
  if (!primitive_tool_kind_ || primitive_press_view_) return;
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  primitive_modifiers_ = modifiers;
  pointer_view_ = view;
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  const auto world = snap_primitive_world(view);
  const auto result = editor_.creation.begin_primitive_creation(*primitive_tool_kind_, world);
  if (!result.ok) { active_snap_.reset(); status_changed_(QString::fromStdString(result.message)); return; }
  primitive_press_view_ = view;
  primitive_start_world_ = world;
  gesture_updates_.begin_gesture();
  grabMouse();
  update_overlays();
  changed_();
}

void ProductCanvas::update_primitive_draw(QPointF view) {
  if (!primitive_press_view_) return;
  const auto world = snap_primitive_world(view);
  const auto result = editor_.creation.update_primitive_creation(world,
      primitive_modifiers_.testFlag(Qt::ShiftModifier), primitive_modifiers_.testFlag(Qt::AltModifier));
  if (!result.ok) {
    cancel_primitive_draw();
    status_changed_(QString::fromStdString(result.message));
    return;
  }
  // The shared value refresh presents once before the shell's sampled controls,
  // with current canvas overlays. A second Present stalls pointer input.
  notify_value_preview();
}

void ProductCanvas::finish_primitive_draw(QPointF view, Qt::KeyboardModifiers modifiers) {
  if (!primitive_press_view_) return;
  if (QLineF(*primitive_press_view_, view).length() < 4.0) {
    cancel_primitive_draw();
    return;
  }
  if (primitive_modifiers_ != modifiers) gesture_updates_.begin_gesture();
  primitive_modifiers_ = modifiers;
  pointer_view_ = view;
  gesture_updates_.flush(view);
  if (!primitive_press_view_) return;
  primitive_press_view_.reset();
  active_snap_.reset();
  gesture_updates_.discard();
  const auto result = editor_.session.commit_transaction();
  releaseMouse();
  submit_scene();
  if (result.ok) {
    editor_.tools.set_canvas_widget_mode(core::CanvasWidgetMode::parameter_widgets);
    activate_move_tool(false);
  } else {
    status_changed_(QString::fromStdString(result.message));
    update_overlays();
    changed_();
  }
}

void ProductCanvas::cancel_primitive_draw() {
  if (!primitive_press_view_) return;
  primitive_press_view_.reset();
  active_snap_.reset();
  gesture_updates_.discard();
  (void)editor_.session.cancel_transaction();
  releaseMouse();
  submit_scene_and_overlays();
  changed_();
}

}  // namespace vecto::ui::windows
