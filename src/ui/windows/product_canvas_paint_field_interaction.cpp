#include "product_canvas.hpp"
#include "camera_gizmo_overlay.hpp"
#include "../tablet_input.hpp"
#include "effect_handle_properties.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/paint_tip.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/spatial_scene.hpp"
#include "vecto/core/spatial_viewport.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QDebug>
#include <chrono>
#include <ranges>
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

const core::FieldIntent* ProductCanvas::selected_paint_field() const {
  if (!editor_.session.selection().primary || editor_.session.selection().ordered.size() != 1) return nullptr;
  const auto* field = editor_.session.displayed_document().find_field(*editor_.session.selection().primary);
  return field && field->kind == core::FieldKind::paint ? field : nullptr;
}

bool ProductCanvas::paint_brush_tool_active() const noexcept {
  return paint_field_tool_active_ && paint_brush_auto_create_layer_;
}

void ProductCanvas::activate_paint_field_tool(bool auto_create_layer) {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  if (!auto_create_layer && !selected_paint_field() && !paint_layer_selected() && !selected_weighted_binding()) {
    status_changed_(QStringLiteral("Select one Paint Field, Paint Layer or Weighted Rig Binding to paint"));
    return;
  }
  artistic_text_tool_active_ = false;
  point_cloud_tool_active_ = false;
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
  stroke_width_tool_active_ = false;
  paint_field_tool_active_ = true;
  // A selected Paint Field is painted with the Paint Brush as well.
  paint_brush_auto_create_layer_ = auto_create_layer || paint_layer_selected() || selected_paint_field();
  if (paint_brush_auto_create_layer_ && paint_field_brush().mode != core::PaintFieldBrushMode::paint &&
      paint_field_brush().mode != core::PaintFieldBrushMode::erase) {
    auto brush = paint_field_brush();
    brush.mode = core::PaintFieldBrushMode::paint;
    set_paint_field_brush(brush);
  }
  if (!paint_field_flow_connected_) {
    paint_field_flow_connected_ = true;
    paint_field_flow_timer_.setTimerType(Qt::PreciseTimer);
    paint_field_flow_timer_.setInterval(33);
    // Airbrush: while the pointer rests, Flow keeps building toward Strength.
    connect(&paint_field_flow_timer_, &QTimer::timeout, this, [this] {
      if (paint_field_gesture_ && paint_field_gesture_->liquify_hold) {
        if (const auto& dab = paint_field_gesture_->liquify_last_dab) {
          paint_field_gesture_->pending_ops.push_back({core::PaintStrokeOp::Kind::dab, *dab, 0.0});
          stream_paint_field_gesture();
        }
        return;
      }
      if (!paint_field_gesture_ || !paint_field_gesture_->last_local || !paint_field_gesture_->stroke) return;
      paint_field_dab(*paint_field_gesture_->last_local, paint_field_gesture_->last_pressure);
      stream_paint_field_gesture();
    });
  }
  const QPoint hover = mapFromGlobal(vecto::ui::TabletInput::cursor_position());
  if (rect().contains(hover)) pointer_view_ = QPointF(hover);
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  status_changed_(selected_paint_field() ? QStringLiteral("Paint Field · the brush's coverage is the value · Shift straight line · Ctrl opposite · Alt-drag adjusts size")
      : paint_brush_auto_create_layer_ ? QStringLiteral("Paint Layer · Shift straight line · Ctrl opposite · Alt-drag adjusts size")
      : QStringLiteral("Bone Weights · click a Bone to paint it · Shift straight line · Ctrl+Shift Smooth · Ctrl subtract · Alt-drag radius"));
  submit_scene_and_overlays(); changed_();
}

bool ProductCanvas::begin_paint_field_stroke(QPointF view, Qt::KeyboardModifiers modifiers) {
  // Pause new cache jobs before preparing the stroke; its gesture keeps this pause until pen-up.
  core::PlaybackForeground foreground;
  // Paint Fields are painted by the Paint Brush too, through a raster of their values.
  if (paint_brush_tool_active() || paint_layer_selected() || selected_paint_field()) {
    const auto trace_start = std::chrono::steady_clock::now();
    const bool began = begin_paint_layer_stroke(view, modifiers);
    VECTO_PAINT_TRACE("UI press: stroke start %.1f ms (began=%d)", core::paint_trace_since(trace_start), int(began));
    return began;
  }
  if (selected_weighted_binding()) return begin_rig_weight_stroke(view, modifiers);
  return false;
}

void ProductCanvas::paint_field_dab(core::Point local, double pressure) {
  auto& gesture = *paint_field_gesture_;
  const auto& brush = gesture.brush;
  const double size = brush.pressure_size ? std::max(0.05, pressure) : 1.0;
  const double amount = brush.pressure_strength ? pressure : 1.0;
  // Radius stays in world units so the brush is round on screen, even on a
  // non-uniformly scaled Field; its local footprint becomes an ellipse.
  if (gesture.stroke->mode() == core::PaintFieldBrushMode::grab) {
    // Grab warps along each pointer movement with the size fixed at the press;
    // pressure only scales how strongly paint follows.
    if (gesture.grab_previous)
      gesture.stroke->grab({*gesture.grab_previous, brush.radius, brush.hardness, brush.strength * amount,
                            1.0, gesture.to_world}, local);
    gesture.grab_previous = local;
    return;
  }
  gesture.stroke->dab({local, brush.radius * size, brush.hardness, brush.strength * amount, brush.flow, gesture.to_world});
}

void ProductCanvas::stream_paint_field_gesture() {
  auto& gesture = *paint_field_gesture_;
  if (gesture.raster) {
    // Never wait for the kernel: queue this frame's dabs, show what is ready.
    if (gesture.companion) {
      gesture.companion->submit(gesture.pending_ops);
      if (auto tiles = gesture.companion->take_published()) {
        const auto result = editor_.paint_layers.stream_paint_layer_tiles(gesture.companion_field, std::move(*tiles));
        if (!result.ok) { failed_(QString::fromStdString(result.message)); cancel_paint_field_stroke(); return; }
      }
    }
    const auto trace_start = std::chrono::steady_clock::now();
    const auto trace_ops = gesture.pending_ops.size();
    gesture.raster->submit(std::exchange(gesture.pending_ops, {}));
    double trace_tiles = 0;
    if (auto tiles = gesture.raster->take_published()) {
      const auto result = stream_stroke_tiles(gesture.field, std::move(*tiles), gesture.quick_mask);
      trace_tiles = core::paint_trace_since(trace_start);
      if (!result.ok) {
        failed_(QString::fromStdString(result.message));
        cancel_paint_field_stroke();
        return;
      }
    }
    submit_scene_and_overlays();
    VECTO_PAINT_TRACE("UI move: %zu new ops, show tiles %.1f ms, total %.1f ms", trace_ops, trace_tiles,
                      core::paint_trace_since(trace_start));
    return;
  }
  const auto result = editor_.fields.stream_paint_field_grid(gesture.field, gesture.stroke->grid());
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    cancel_paint_field_stroke();
    return;
  }
  submit_scene_and_overlays();
}

// An Alt-press (Clone Stamp source, ink sample) that moves no further than this is a click, in view pixels.
static constexpr double kCloneStampClickSlop = 4.0;

void ProductCanvas::update_paint_field_stroke(QPointF view) {
  if (!paint_field_gesture_) return;
  auto& gesture = *paint_field_gesture_;
  if (gesture.clone_sample || gesture.color_sample) {
    if (QLineF(gesture.press_view, view).length() <= kCloneStampClickSlop) return;
    // A drag: Alt-drag resizes as in every other mode.
    gesture.clone_sample = false;
    gesture.color_sample = false;
  }
  if (gesture.radius_adjustment) {
    auto brush = paint_field_brush();
    brush.radius = gesture.start_radius + (view.x() - gesture.press_view.x()) * gesture.world_units_per_screen_pixel;
    set_paint_field_brush(brush);
    submit_scene();
    return;
  }
  if (hold_for_pen_pressure(view)) return;
  view = lock_paint_axis(view);
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  const double pressure = gesture.pressure ? std::clamp(paint_field_pressure_.value_or(gesture.last_pressure), 0.0, 1.0) : 1.0;
  if (gesture.raster) {
    add_paint_layer_sample(view);
    stream_paint_field_gesture();
    return;
  }
  if (gesture.weights) { add_rig_weight_sample(view, pressure); return; }
  const auto local = core::transform_point(gesture.inverse_world, world);
  // Dabs are spaced along the pointer path, so fast moves stay continuous and
  // stroke length is unlimited.
  core::PaintFieldDab footprint;
  footprint.radius = gesture.brush.radius; footprint.to_world = gesture.to_world;
  const double spacing = std::max(1.0e-6, core::paint_field_dab_minor_radius(footprint) * 0.2);
  const auto dab = [&](core::Point at, double value) { paint_field_dab(at, value); };
  if (!gesture.last_local || (gesture.stroke && gesture.stroke->mode() == core::PaintFieldBrushMode::grab)) {
    dab(local, pressure);
  } else {
    const auto from = *gesture.last_local;
    const double length = std::hypot(local.x - from.x, local.y - from.y);
    double at = spacing - gesture.carry;
    if (at > length) {
      gesture.carry += length;
      gesture.last_local = local; gesture.last_pressure = pressure;
      return;
    }
    for (; at <= length; at += spacing) {
      const double t = length > 0.0 ? at / length : 1.0;
      dab({from.x + (local.x - from.x) * t, from.y + (local.y - from.y) * t},
          gesture.last_pressure + (pressure - gesture.last_pressure) * t);
    }
    gesture.carry = length - (at - spacing);
  }
  gesture.last_local = local;
  gesture.last_pressure = pressure;
  stream_paint_field_gesture();
}

// Paint Layers: the dabber takes every pointer sample as it arrives, so fast
// corners keep their shape; the kernel work is still streamed once per frame.
void ProductCanvas::add_paint_layer_sample(QPointF view, std::optional<PaintLineSample> line) {
  if (!paint_field_gesture_ || !paint_field_gesture_->raster || paint_field_gesture_->radius_adjustment) return;
  auto& gesture = *paint_field_gesture_;
  // Every pointer sample arrives here (mouse moves too, not only coalesced
  // updates), so the Shift axis lock applies here; a joined line is placed exactly.
  if (!line && hold_for_pen_pressure(view)) return;
  if (!line) view = lock_paint_axis(view);
  if (gesture.last_sample_view == view) return;
  gesture.last_sample_view = view;
  auto world = current_projection().view_to_world({view.x(), view.y()});
  const auto pointer_world = world;
  // A Paint Layer shown as a 3D card paints the flat source pixels under the pointer.
  if (core::spatial_inherited(editor_.session.displayed_document(), gesture.field)) {
    const auto& items = editor_.frame.scene().items.view();
    const auto card = std::ranges::find_if(items, [&](const core::DrawItem& item) {
      return item.owner == gesture.field && item.spatial_card;
    });
    if (card != items.end()) {
      const auto source = core::spatial_unproject(*card, world);
      if (!source) return; // Beyond the card's horizon or clipping range.
      world = *source;
    }
  }
  // Painting through a Rig Binding's pose writes the rest pixels under the pointer.
  if (gesture.brush.paint_through_pose && !gesture.quick_mask) {
    const auto rest = core::rig_binding_rest_point(editor_.session.evaluated_document(), gesture.field, world);
    if (!rest) return;
    world = *rest;
  }
  if (!line && gesture.held_pressure) {
    if (gesture.lock_horizontal) {
      gesture.held_pressure.reset();  // the drag moved on: live pressure again
    } else {
      const double held_at = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
      line = PaintLineSample{*gesture.held_pressure, held_at, gesture.held_size};
    }
  }
  const double pressure = line ? line->pressure
      : gesture.pressure ? std::clamp(paint_field_pressure_.value_or(gesture.last_pressure), 0.0, 1.0) : 1.0;
  const double now = line ? line->time
      : std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  if (!gesture.pen_filter) {
    const auto& preset = editor_.pencil.drawing_brush();
    const bool filtered = preset && gesture.brush.layer_mode != core::PaintStrokeMode::liquify &&
        gesture.brush.layer_mode != core::PaintStrokeMode::heal;
    gesture.pen_filter.emplace(filtered ? preset->brush_behavior.get().pen : core::BrushPenInput{});
  }
  // StreamLine, Stabilization and pressure processing, then the dabber spaces
  // and shapes dabs from the active preset.
  // A joined line's samples are placed exactly; the click that ends it is filtered as usual.
  const auto processed = line ? core::PenInputFilter::Sample{world, pressure, now}
                              : gesture.pen_filter->apply({world, pressure, now}, gesture.pressure);
  gesture.last_pointer_world = pointer_world;
  gesture.recent_ink.emplace_back(now, processed.pressure);
  while (gesture.recent_ink.size() > 1 && gesture.recent_ink.front().first < now - 0.06) gesture.recent_ink.pop_front();
  const auto first_op = gesture.pending_ops.size();
  gesture.dabber->add({processed.position, processed.pressure, gesture.pressure ? pencil_tilt_ : core::Point{}, now,
                       gesture.pressure ? pencil_roll_ : 0.0, line ? line->size : gesture.held_size}, gesture.pending_ops);
  if (gesture.liquify_hold)
    for (auto i = gesture.pending_ops.size(); i > first_op; --i)
      if (const auto& op = gesture.pending_ops[i - 1]; op.kind == core::PaintStrokeOp::Kind::dab) {
        gesture.liquify_last_dab = op.dab;
        break;
      }
  static const bool trace_pen = qEnvironmentVariableIsSet("VECTO_TABLET_CAPTURE_TRACE");
  if (trace_pen) {
    const auto& preset = editor_.pencil.drawing_brush();
    const auto tilt = gesture.pressure ? pencil_tilt_ : core::Point{};
    float shading{};
    std::size_t dabs{};
    for (auto i = first_op; i < gesture.pending_ops.size(); ++i)
      if (const auto& op = gesture.pending_ops[i]; op.kind == core::PaintStrokeOp::Kind::dab) {
        shading = std::max(shading, op.dab.shading[0]); ++dabs;
      }
    qInfo() << "[paint-brush-input]" << "position" << view << "pen-pressure" << gesture.pressure
            << "pressure" << processed.pressure << "tilt-normalized" << QPointF(tilt.x, tilt.y)
            << "preset-shading" << (preset ? preset->brush_tilt_shading : 0.)
            << "tilt-cutoff" << (preset ? preset->brush_tilt_cutoff : 0.)
            << "dabs" << qulonglong(dabs) << "dab-shading" << shading;
  }
  gesture.last_pressure = pressure;
}

// A Shift-drag picks its axis once it has moved this far from the press, in view pixels.
static constexpr double kPaintAxisLockSlop = 4.0;

QPointF ProductCanvas::lock_paint_axis(QPointF view) {
  auto& gesture = *paint_field_gesture_;
  if (gesture.radius_adjustment) return view;
  if (!gesture.axis_lock) {
    // Shift pressed during a stroke locks the rest of it from where the pointer is.
    // Ctrl+Shift is the temporary Blur, not a line.
    const auto held = QGuiApplication::keyboardModifiers();
    if (!held.testFlag(Qt::ShiftModifier) || held.testFlag(Qt::ControlModifier)) return view;
    gesture.axis_lock = true;
    gesture.lock_origin = view;
  }
  const QPointF origin = gesture.lock_origin;
  const QPointF delta = view - origin;
  if (!gesture.lock_horizontal) {
    // Until the drag shows its direction, the brush stays at the lock's start.
    if (std::max(std::abs(delta.x()), std::abs(delta.y())) < kPaintAxisLockSlop) return origin;
    gesture.lock_horizontal = std::abs(delta.x()) >= std::abs(delta.y());
  }
  if (*gesture.lock_horizontal) return {view.x(), origin.y()};
  return {origin.x(), view.y()};
}

// Shift-click: a straight line from where the last stroke on this target ended to
// the click, at that stroke's end pressure (its peak just before the pen lifted).
// The click keeps that pressure until the drag moves on; the brush's taper and
// dynamics treat the line as the start of this stroke.
// Strokes this many apart in the undo history still join; older ends are dropped.
static constexpr std::size_t kPaintLineAnchorLimit = 64;

void ProductCanvas::remember_paint_line_anchor(PaintLineAnchor anchor) {
  anchor.undo_size = editor_.session.undo_size();
  anchor.document = editor_.session.document_session_generation();
  // A new step clears Redo: ends of undone strokes can never come back.
  std::erase_if(paint_line_anchors_, [&](const PaintLineAnchor& kept) {
    return kept.undo_size >= anchor.undo_size || kept.document != anchor.document;
  });
  if (paint_line_anchors_.size() >= kPaintLineAnchorLimit) paint_line_anchors_.erase(paint_line_anchors_.begin());
  paint_line_anchors_.push_back(anchor);
}

const ProductCanvas::PaintLineAnchor* ProductCanvas::current_paint_line_anchor(core::PaintStrokeMode mode) const {
  const auto undo_size = editor_.session.undo_size();
  const auto document = editor_.session.document_session_generation();
  // The newest stroke end whose stroke Undo has not taken back.
  for (auto it = paint_line_anchors_.rbegin(); it != paint_line_anchors_.rend(); ++it)
    if (it->document == document && it->undo_size <= undo_size && it->mode == mode) return &*it;
  return nullptr;
}

bool ProductCanvas::paint_line_target_current(const PaintLineAnchor& anchor) const {
  if (quick_mask_painting()) return anchor.quick_mask && anchor.target == *editor_.paint_layers.pixel_selection_target();
  if (anchor.quick_mask) return false;
  if (const auto* field = selected_paint_field()) return anchor.target == field->id;
  const auto* layer = selected_paint_layer();
  if (!layer) return false;
  if (anchor.target == layer->id) return true;
  const auto sublayers = editor_.paint_layers.drawing_sublayers(layer->id);
  return anchor.target == sublayers.lines || anchor.target == sublayers.areas;
}

// Shift held over the canvas: the outline of the line a click would draw, from
// the join point (at its stroke's end pressure) to the pointer.
void ProductCanvas::append_paint_line_preview(renderer::CanvasOverlay& overlay, core::Point end, double radius) const {
  const auto mode = paint_layer_mode_for_modifiers(paint_layer_base_mode(), true, false);
  if (mode == core::PaintStrokeMode::liquify) return;
  const auto* anchor = current_paint_line_anchor(mode);
  if (!anchor || !paint_line_target_current(*anchor)) return;
  const auto start = anchor->world;
  const double length = std::hypot(end.x - start.x, end.y - start.y);
  if (length <= 1e-9) return;
  const double held = paint_field_brush().pressure_size ? std::max(0.05, anchor->pressure) : 1.0;
  const double r = radius * held * anchor->size;  // a line carries on at the size the stroke ended with
  const double along = std::atan2(end.y - start.y, end.x - start.x);
  constexpr int kHalfSegments = 24;
  // A capsule: the half circle around the end, then the one around the start.
  for (const auto& [center, from] : {std::pair{end, along - std::numbers::pi / 2},
                                     std::pair{start, along + std::numbers::pi / 2}})
    for (int index = 0; index <= kHalfSegments; ++index) {
      const double angle = from + std::numbers::pi * index / kHalfSegments;
      overlay.paint_line_preview.push_back({center.x + std::cos(angle) * r, center.y + std::sin(angle) * r});
    }
}

// Shift+Alt-drag right after a Shift-click line redraws it with the dragged end
// size. Each redraw replaces the line's undo step (Undo, stroke, commit) inside
// one event, so no frame ever shows the layer without it.
bool ProductCanvas::begin_paint_line_resize(QPointF view, Qt::KeyboardModifiers modifiers) {
  if (!paint_line_edit_ || !modifiers.testFlag(Qt::ShiftModifier) || !modifiers.testFlag(Qt::AltModifier) ||
      modifiers.testFlag(Qt::ControlModifier))
    return false;
  const auto line = *paint_line_edit_;
  if (line.history != editor_.session.history_revision() || editor_.session.transaction_active()) {
    paint_line_edit_.reset();
    return false;
  }
  if (paint_layer_mode_for_modifiers(paint_layer_base_mode(), true, false) != line.mode) return false;
  paint_line_resize_ = PaintLineResize{line, view.x(), line.end_size};
  status_changed_(QStringLiteral("Line end %1% · drag left or right · Esc restores it").arg(std::lround(line.end_size * 100.0)));
  return true;
}

bool ProductCanvas::redraw_paint_line(double size) {
  const auto& line = paint_line_resize_->line;
  const auto end = current_projection().world_to_view(line.end);
  const QPointF end_view{end.x, end.y};
  // Undo, stroke start, streaming and commit each want to show a frame; only the
  // finished line may reach the screen, or the layer flashes without it.
  hold_scene_submits_ = true;
  bool redrawn = editor_.session.undo().ok;
  if (redrawn) {
    paint_line_end_size_ = size;
    const bool began = begin_paint_layer_stroke(end_view, Qt::ShiftModifier);
    paint_line_end_size_.reset();
    if (began && paint_field_gesture_ && paint_field_gesture_->joined) {
      const auto pen = paint_field_pressure_;  // pen-up clears it, but the pen is still down
      finish_paint_field_stroke(end_view);  // commits and records the line for the next resize
      paint_field_pressure_ = pen;
      redrawn = paint_line_edit_.has_value();
      if (redrawn) paint_line_resize_->line.history = paint_line_edit_->history;
    } else {
      // The line cannot be redrawn: put the last version back.
      if (paint_field_gesture_) cancel_paint_field_stroke();
      (void)editor_.session.redo();
      redrawn = false;
    }
  }
  hold_scene_submits_ = false;
  submit_scene_and_overlays();
  if (!redrawn) changed_();
  return redrawn;
}

void ProductCanvas::update_paint_line_resize(QPointF view) {
  if (!paint_line_resize_) return;
  auto& resize = *paint_line_resize_;
  // 200 view pixels to the right grows the end e times; to the left shrinks it the same way.
  const double size = std::clamp(resize.line.end_size * std::exp((view.x() - resize.press_x) / 200.0), 0.05, 8.0);
  if (std::abs(size - resize.size) < 0.01) return;
  resize.size = size;
  if (!redraw_paint_line(size)) {
    paint_line_resize_.reset();
    releaseMouse();
    return;
  }
  status_changed_(QStringLiteral("Line end %1% · drag left or right · Esc restores it").arg(std::lround(size * 100.0)));
}

void ProductCanvas::cancel_paint_line_resize() {
  if (!paint_line_resize_) return;
  if (std::abs(paint_line_resize_->size - paint_line_resize_->line.end_size) > 1e-9)
    (void)redraw_paint_line(paint_line_resize_->line.end_size);
  paint_line_resize_.reset();
}

void ProductCanvas::join_paint_line(QPointF view) {
  auto& gesture = *paint_field_gesture_;
  const auto* anchor = current_paint_line_anchor(gesture.mode);
  if (!gesture.raster || gesture.radius_adjustment || !anchor || anchor->target != gesture.field ||
      anchor->quick_mask != gesture.quick_mask)
    return;
  const auto from_point = current_projection().world_to_view(anchor->world);
  const QPointF from{from_point.x, from_point.y};
  const double length = QLineF(from, view).length();
  if (length < 1.0) return;
  const double pressure = gesture.pressure ? anchor->pressure : 1.0;
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  // Spread the line over the time of a brisk stroke, so speed-driven dynamics stay calm.
  const double duration = std::max(0.05, length / 2000.0);
  // The line carries on at the size the last stroke ended with, unless Shift+Alt is resizing its end.
  const double start_size = anchor->size;
  const double end_size = std::max(0.02, paint_line_end_size_.value_or(start_size));
  add_paint_layer_sample(from, PaintLineSample{pressure, now - duration, start_size});
  // A point just short of the click keeps the line straight whichever way the drag continues.
  const double before = std::max(0.0, length - 2.0) / length;
  if (before > 0.0)
    add_paint_layer_sample(from + (view - from) * before,
                           PaintLineSample{pressure, now - duration * (1.0 - before), std::lerp(start_size, end_size, before)});
  gesture.held_pressure = pressure;
  gesture.held_size = end_size;
  gesture.joined = true;
}

namespace {
// How recently the pen must have hovered for a mouse press to count as its contact.
constexpr auto kPenHoverRecent = std::chrono::milliseconds{200};
// How long a stroke holds its first sample for the pen's pressure.
constexpr auto kPenPressureWait = std::chrono::milliseconds{60};
}  // namespace

// Through Wintab the driver's mouse press and the tablet packets arrive separately, and
// the press sometimes comes first. Deciding pressure from that press alone made the
// whole stroke full pressure, so a press right after pen hover waits for the pen.
void ProductCanvas::begin_paint_pen_pressure(PaintFieldGesture& gesture) const {
  gesture.pressure = paint_field_pressure_.has_value();
  const auto now = std::chrono::steady_clock::now();
  if (!gesture.pressure && now - paint_pen_seen_ < kPenHoverRecent) {
    gesture.pressure = true;
    gesture.awaiting_pen = now;
  }
}

bool ProductCanvas::hold_for_pen_pressure(QPointF view) {
  if (!paint_field_gesture_ || !paint_field_gesture_->awaiting_pen) return false;
  auto& gesture = *paint_field_gesture_;
  const auto waited = std::chrono::steady_clock::now() - *gesture.awaiting_pen;
  if (!paint_field_pressure_ && waited < kPenPressureWait) {
    if (!gesture.held_pen_view) gesture.held_pen_view = view;
    return true;
  }
  release_held_pen_sample();
  return false;
}

// Paints the held first sample: with pen pressure if it arrived, else at full pressure.
void ProductCanvas::release_held_pen_sample() {
  if (!paint_field_gesture_ || !paint_field_gesture_->awaiting_pen) return;
  auto& gesture = *paint_field_gesture_;
  gesture.awaiting_pen.reset();
  if (!paint_field_pressure_) gesture.pressure = false;
  if (const auto held = std::exchange(gesture.held_pen_view, std::nullopt)) update_paint_field_stroke(*held);
}

void ProductCanvas::finish_paint_field_stroke(QPointF view) {
  if (!paint_field_gesture_) return;
  release_held_pen_sample();
  if (!paint_field_gesture_) return;  // A failed stream cancels the gesture.
  paint_field_flow_timer_.stop();
  paint_field_updates_.flush(view);
  paint_field_updates_.discard();
  if (!paint_field_gesture_) return; // A failed stream cancels the gesture.
  if (paint_field_gesture_->clone_sample) set_clone_stamp_source(paint_field_gesture_->press_view);
  if (paint_field_gesture_->color_sample) sample_paint_brush_color();
  std::optional<PaintLineAnchor> stroke_end;
  std::optional<PaintLineEdit> line_edit;
  if (const auto& gesture = *paint_field_gesture_;
      !gesture.radius_adjustment && gesture.raster && gesture.last_pointer_world) {
    stroke_end = PaintLineAnchor{gesture.field, gesture.quick_mask, *gesture.last_pointer_world,
                                 std::ranges::max(gesture.recent_ink | std::views::values)};
    stroke_end->mode = gesture.mode;
    stroke_end->size = gesture.held_size;
    // A Shift-click line that never dragged on stays adjustable with Shift+Alt.
    if (gesture.joined && !gesture.lock_horizontal)
      line_edit = PaintLineEdit{*gesture.last_pointer_world, gesture.mode, gesture.held_size, 0};
  }
  if (paint_field_gesture_->weights) {
    finish_rig_weight_stroke();
  } else if (!paint_field_gesture_->radius_adjustment && paint_field_gesture_->heal) {
    finish_heal_stroke();
  } else if (!paint_field_gesture_->radius_adjustment && paint_field_gesture_->raster) {
    const auto trace_start = std::chrono::steady_clock::now();
    // The worker keeps pace during the stroke; only the last queued dabs and
    // a tapered stroke end remain.
    paint_field_gesture_->dabber->finish(paint_field_gesture_->pending_ops);
    core::ActionResult result{true, {}};
    if (auto& companion = paint_field_gesture_->companion) {
      companion->submit(paint_field_gesture_->pending_ops);
      result = editor_.paint_layers.stream_paint_layer_tiles(paint_field_gesture_->companion_field, companion->finish());
    }
    paint_field_gesture_->raster->submit(std::exchange(paint_field_gesture_->pending_ops, {}));
    if (paint_field_gesture_->quick_mask)
      result = commit_quick_mask(paint_field_gesture_->field, paint_field_gesture_->raster->finish());
    else if (paint_field_gesture_->field_raster)
      result = finish_paint_field_raster(paint_field_gesture_->raster->finish());
    else {
      if (result.ok)
        result = editor_.paint_layers.stream_paint_layer_tiles(paint_field_gesture_->field, paint_field_gesture_->raster->finish());
      if (result.ok) result = editor_.session.commit_transaction();
      else (void)editor_.session.cancel_transaction();
    }
    if (!editor_.paint_layers.finish_liquify_sessions(result.ok))
      status_changed_(QStringLiteral("Liquify could not run on the GPU, so this stroke stopped warping"));
    VECTO_PAINT_TRACE("UI pen-up: finish and commit %.1f ms", core::paint_trace_since(trace_start));
    if (!result.ok) failed_(QString::fromStdString(result.message));
    // The stroke changed only its layer: what lies below it is still current.
    else if (paint_backdrop_ && paint_backdrop_->layer == paint_field_gesture_->field)
      paint_backdrop_->generation = editor_.frame.scene().generation;
  } else if (!paint_field_gesture_->radius_adjustment) {
    paint_field_gesture_->stroke->simplify();
    const bool truncated = paint_field_gesture_->stroke->truncated();
    auto result = editor_.fields.stream_paint_field_grid(paint_field_gesture_->field, paint_field_gesture_->stroke->grid());
    if (result.ok) result = editor_.session.commit_transaction();
    else (void)editor_.session.cancel_transaction();
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else if (truncated) status_changed_(QStringLiteral("Paint Field detail budget reached; raise Detail or use a larger brush"));
  }
  if (stroke_end) {
    remember_paint_line_anchor(*stroke_end);
    paint_line_edit_ = line_edit;
    if (paint_line_edit_) paint_line_edit_->history = editor_.session.history_revision();
  }
  const auto trace_end = std::chrono::steady_clock::now();
  paint_field_gesture_.reset();
  paint_field_pressure_.reset();
  submit_scene_and_overlays(); changed_();
  resume_playback_cache_after_stroke();
  VECTO_PAINT_TRACE("UI pen-up: release, redraw and changed %.1f ms", core::paint_trace_since(trace_end));
}

void ProductCanvas::cancel_paint_field_stroke() {
  if (!paint_field_gesture_) return;
  paint_field_flow_timer_.stop();
  paint_field_updates_.discard();
  const bool radius = paint_field_gesture_->radius_adjustment;
  const double original_radius = paint_field_gesture_->start_radius;
  // The field holds the cancelled dabs: the next stroke starts over from the pixels.
  if (!radius) editor_.paint_layers.clear_liquify_sessions();
  if (paint_field_gesture_->quick_mask) quick_mask_tiles_.reset();  // drop the canceled stroke's tiles
  paint_field_gesture_.reset();
  paint_field_pressure_.reset();
  if (radius) {
    auto brush = paint_field_brush();
    brush.radius = original_radius;
    set_paint_field_brush(brush);
  } else if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  submit_scene_and_overlays(); changed_();
  resume_playback_cache_after_stroke();
}

void ProductCanvas::append_paint_field_brush_overlay(renderer::CanvasOverlay& overlay) const {
  if (!paint_field_tool_active_ || !pointer_view_ ||
      (!paint_brush_tool_active() && !selected_paint_field() && !paint_layer_selected() && !selected_weighted_binding())) return;
  const auto center = current_projection().view_to_world({pointer_view_->x(), pointer_view_->y()});
  const auto modifiers = QGuiApplication::keyboardModifiers();
  const auto mode = paint_field_gesture_ && paint_field_gesture_->stroke
      ? paint_field_gesture_->stroke->mode()
      : paint_field_mode_for_modifiers(paint_field_base_mode(), modifiers.testFlag(Qt::ShiftModifier),
                                       modifiers.testFlag(Qt::ControlModifier));
  double radius = paint_field_brush().radius;
  overlay.show_point_cloud_brush = true;
  overlay.point_cloud_brush_center = center;
  using Mode = core::PaintFieldBrushMode;
  overlay.point_cloud_brush_mode = mode == Mode::erase ? core::PointCloudBrushMode::erase
      : mode == Mode::blur ? core::PointCloudBrushMode::relax : mode == Mode::grab ? core::PointCloudBrushMode::grab
      : mode == Mode::inflate ? core::PointCloudBrushMode::value : mode == Mode::pinch ? core::PointCloudBrushMode::orient
      : core::PointCloudBrushMode::spray;
  // Keep a consistent radius circle, including image and shaped brush tips.
  overlay.point_cloud_brush_fill.reset();
  if (const auto& preset = editor_.pencil.drawing_brush(); preset && paint_layer_selected()) {
    // Retain the preset's hover-pressure sizing and optional paint-color fill.
    const auto& pen = preset->brush_behavior.get().pen;
    if (const auto& size = preset->brush_behavior.get().mappings[0];
        !paint_field_gesture_ && size.control == core::BrushControl::pressure && pen.hover_pressure < 1) {
      core::BrushInput light, full;
      light.pressure = std::clamp(pen.hover_pressure, 0.0, 1.0);
      const double reference = core::sample_brush_mapping(size, 1, full, .5, true);
      if (reference > 1e-6) radius *= std::clamp(core::sample_brush_mapping(size, 1, light, .5, true) / reference, 0.0, 10.0);
    }
    if (pen.hover_fill && !paint_field_gesture_ && paint_layer_base_mode() != core::PaintStrokeMode::clone)
      overlay.point_cloud_brush_fill = paint_field_brush().color;
  }
  const double screen_radius = radius * current_projection().scale;
  const auto segments = static_cast<std::size_t>(std::clamp(std::ceil(screen_radius * std::numbers::pi / 3.0), 48.0, 256.0));
  overlay.point_cloud_brush_outline.clear();
  overlay.point_cloud_brush_outline.reserve(segments + 1);
  for (std::size_t index = 0; index <= segments; ++index) {
    const double angle = static_cast<double>(index) / static_cast<double>(segments) * std::numbers::pi * 2.0;
    overlay.point_cloud_brush_outline.push_back({center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius});
  }
  if (!paint_field_gesture_ && modifiers.testFlag(Qt::ShiftModifier) && !modifiers.testFlag(Qt::ControlModifier) &&
      !modifiers.testFlag(Qt::AltModifier))
    append_paint_line_preview(overlay, center, paint_field_brush().radius);
  if (paint_layer_selected()) {
    append_clone_stamp_overlay(overlay, center, radius);
    // Alt in Clone Stamp samples: the cursor becomes a target over the sampled point.
    if (!paint_field_gesture_ && paint_layer_base_mode() == core::PaintStrokeMode::clone && clone_stamp_alt_)
      overlay.point_cloud_brush_mode = core::PointCloudBrushMode::place;
  }
}

bool ProductCanvas::canvas_visible(const core::Document& document, const core::Uuid& owner) const {
  return editor_.evaluation.canvas_isolation().visible(document, owner);
}

std::optional<core::Uuid> ProductCanvas::canvas_group_scope() const {
  const auto& isolation = editor_.evaluation.canvas_isolation();
  if (isolation.active() && (!canvas_group_ || !isolation.contains(editor_.session.document(), *canvas_group_)))
    return std::nullopt;
  if (const auto plane = editor_.perspective.drawing_plane(); plane && editor_.perspective.perspective_plane_available(*plane)) {
    const bool inside = std::ranges::all_of(editor_.session.selection().ordered, [&](const core::Uuid& id) {
      return core::perspective_ancestor(editor_.session.document(), id, core::PerspectiveRole::plane) == plane;
    });
    if (inside && !canvas_group_) return plane;
  }
  if (!canvas_group_ || canvas_group_session_ != editor_.session.document_session_generation() ||
      !editor_.session.document().find_group(*canvas_group_)) return std::nullopt;
  // An explicit hierarchy selection outside the entered branch leaves that scope.
  for (const auto& selected : editor_.session.selection().ordered) {
    auto parent = editor_.session.document().parent_of(selected);
    while (parent && parent != canvas_group_) parent = editor_.session.document().parent_of(*parent);
    if (!parent) return std::nullopt;
  }
  return canvas_group_;
}

std::optional<core::Uuid> ProductCanvas::semantic_reference_at(QPointF point) const {
  const auto projection = current_projection();
  const auto world = projection.view_to_world({point.x(), point.y()});
  for (const auto* item : editor_.frame.hit_order(world)) {
    if (!item || !editor_.frame.hits(*item, world, 3.0 / projection.scale)) continue;
    const auto owner = canvas_pick_owner(editor_.evaluation.canvas_selection_owner(*item));
    if (owner && canvas_visible(editor_.session.document(), *owner) &&
        !editor_.session.document().effective_lock(*owner, core::LockScope::selection)) return owner;
  }
  return std::nullopt;
}

std::optional<core::Uuid> ProductCanvas::canvas_pick_owner(core::Uuid owner) const {
  const auto& isolation = editor_.evaluation.canvas_isolation();
  const auto boundary = isolation.root_for(editor_.session.document(), owner);
  if (isolation.active() && !boundary) return std::nullopt;
  const auto scope = canvas_group_scope();
  if (scope == owner) return std::nullopt;
  auto parent = editor_.session.document().parent_of(owner);
  while (parent && parent != scope && owner != boundary) {
    if (editor_.session.document().find_group(*parent)) owner = *parent;
    if (parent == boundary) break;
    parent = editor_.session.document().parent_of(*parent);
  }
  if (scope && parent != scope) return std::nullopt;
  return owner;
}

ProductCanvas::SelectedGeometry ProductCanvas::empty_parent_geometry(
    const core::ManipulationProxy& proxy) const {
  auto bounds = proxy.local_bounds;
  const auto projection = current_projection();
  const auto& world = proxy.world_matrix;
  const auto origin = core::transform_point(world, {});
  const auto x = core::transform_point(world, {1, 0});
  const auto y = core::transform_point(world, {0, 1});
  const double sx = std::hypot(x.x - origin.x, x.y - origin.y) * projection.scale;
  const double sy = std::hypot(y.x - origin.x, y.y - origin.y) * projection.scale;
  const double width = sx > 1e-9 ? std::max(bounds.width, 48.0 / sx) : bounds.width;
  const double height = sy > 1e-9 ? std::max(bounds.height, 48.0 / sy) : bounds.height;
  bounds.x -= (width - bounds.width) * 0.5;
  bounds.y -= (height - bounds.height) * 0.5;
  bounds.width = width;
  bounds.height = height;
  return {bounds, world};
}

std::vector<ProductCanvas::ParentMarker> ProductCanvas::empty_parent_markers() const {
  std::vector<ParentMarker> markers;
  const auto& document = editor_.session.displayed_document();
  // A 3-D Group's marker sits on its pivot as drawn through the camera the frame was rendered with
  // (the gizmo's rule; TRACK-003 T3b fix m3): a placed card's marker sits on the card. 2-D Groups
  // and cameras keep their 2-D marker. One camera per artboard per call. Through the camera's lens as
  // the card is drawn (TRACK-004 T4a fix M1).
  std::vector<std::pair<core::Uuid, std::optional<core::CameraView>>> views;
  const auto through_camera = [&](const core::Uuid& owner, core::Point local) -> std::optional<core::Point> {
    // (A camera keeps its 2-D marker: it is not drawn through itself.)
    const auto* board = core::spatial_inherited(document, owner) && !core::camera_of(document, owner) ? document.owning_artboard(owner) : nullptr;
    if (!board) return std::nullopt;
    auto view = std::ranges::find(views, board->id, &std::pair<core::Uuid, std::optional<core::CameraView>>::first);
    if (view == views.end()) view = views.insert(views.end(), {board->id, spatial_editor_view(board->id)});
    const auto world = view->second ? core::spatial_world(document, owner) : std::nullopt;
    const auto at = world ? core::project_spatial_view_point(*view->second, world->map({local.x, local.y, 0})) : std::nullopt;
    return at ? std::optional{core::transform_point(core::affine_from(board->transform), *at)} : std::nullopt;
  };
  for (const auto& proxy : editor_.frame.scene().manipulation_proxies) {
    if (!proxy.empty_parent || !canvas_visible(document, proxy.owner)) continue;
    if (const auto* group = document.find_group(proxy.owner); (group && group->alembic_proxy) || document.motion_tracking.find(proxy.owner)) continue;
    // Expired Trails stay visually empty; their proxy still supports hierarchy-selected gizmos.
    if (const auto* generate = document.find_generate_modifier(proxy.owner);
        generate && generate->kind == core::GenerateModifierKind::trail) continue;
    const bool selected = std::ranges::find(editor_.session.selection().ordered, proxy.owner) !=
        editor_.session.selection().ordered.end();
    const auto target = canvas_pick_owner(proxy.owner);
    bool exposed = target == proxy.owner;
    // Retained source proxies must not become ordinary picks through a consumer.
    for (auto parent = document.parent_of(proxy.owner); parent;
         parent = document.parent_of(*parent)) {
      if (document.find_boolean(*parent) || document.find_bend(*parent) ||
          document.find_generate_modifier(*parent)) exposed = false;
    }
    if (!selected && !exposed) continue;
    const auto& local = proxy.local_bounds;
    const core::Point centre{local.x + local.width * 0.5, local.y + local.height * 0.5};
    markers.push_back({proxy.owner, through_camera(proxy.owner, centre).value_or(core::transform_point(proxy.world_matrix, centre)),
        selected, exposed && !document.effective_lock(proxy.owner, core::LockScope::selection)});
  }
  return markers;
}

const core::EvaluatedArtboard* ProductCanvas::clipping_artboard(const core::Uuid& owner) const {
  const auto* intent = editor_.session.document().owning_artboard(owner);
  if (!intent) return nullptr;
  const auto& boards = editor_.frame.scene().artboards;
  const auto board = std::ranges::find(boards, intent->id, &core::EvaluatedArtboard::id);
  return board == boards.end() ? nullptr : &*board;
}

bool ProductCanvas::shown_on_artboard(const core::Uuid& owner, core::Point world) const {
  const auto* board = clipping_artboard(owner);
  if (!board) return true;
  const auto local = core::inverse_transformed_point(world, board->transform);
  return local && local->x >= 0.0 && local->x <= board->width &&
         local->y >= 0.0 && local->y <= board->height;
}

std::optional<core::Rect> ProductCanvas::bounds_shown_on_artboard(
    const core::Uuid& owner, core::Rect world_bounds) const {
  const auto* board = clipping_artboard(owner);
  if (!board) return world_bounds;
  const auto clip = core::transformed_bounds(
      core::Rect{0.0, 0.0, board->width, board->height}, board->transform);
  const double left = std::max(world_bounds.x, clip.x);
  const double top = std::max(world_bounds.y, clip.y);
  const double right = std::min(world_bounds.x + world_bounds.width, clip.x + clip.width);
  const double bottom = std::min(world_bounds.y + world_bounds.height, clip.y + clip.height);
  if (left > right || top > bottom) return std::nullopt;
  return core::Rect{left, top, right - left, bottom - top};
}

std::vector<core::Uuid> ProductCanvas::canvas_pick_candidates(QPointF view) const {
  std::vector<core::Uuid> result;
  const auto projection = current_projection();
  const auto world = projection.view_to_world({view.x(), view.y()});
  // A click outside an object's artboard never picks it: nothing of it shows there.
  const auto append = [&](const std::optional<core::Uuid>& target) {
    if (target && !editor_.session.document().effective_lock(*target, core::LockScope::selection) &&
        shown_on_artboard(*target, world) &&
        std::ranges::find(result, *target) == result.end()) result.push_back(*target);
  };
  append(null_shape_at(view));
  // A camera gizmo stands outside the board it looks at: it skips the artboard test. Its body comes
  // before the artwork under it; a field-of-view line only after (repeated clicks still reach it).
  const auto camera = camera_gizmo_at(camera_gizmos(), projection, {view.x(), view.y()});
  const auto append_camera = [&] {
    if (camera && !editor_.session.document().effective_lock(camera->camera, core::LockScope::selection) &&
        std::ranges::find(result, camera->camera) == result.end()) result.push_back(camera->camera);
  };
  if (camera && camera->body) append_camera();
  const auto markers = empty_parent_markers();
  for (auto marker = markers.rbegin(); marker != markers.rend(); ++marker) {
    const auto point = projection.world_to_view(marker->world);
    if (marker->pickable && QRectF(point.x - 7, point.y - 7, 14, 14).contains(view))
      append(marker->owner);
  }
  for (const auto* item : editor_.frame.hit_order(world)) {
    if (editor_.frame.hits(*item, world, 3.0 / projection.scale))
      append(canvas_pick_owner(editor_.evaluation.canvas_selection_owner(*item)));
  }
  append_camera();
  if (result.empty()) for (const auto& cloud : point_cloud_hits(view))
    append(canvas_pick_owner(cloud));
  return result;
}

void ProductCanvas::include_empty_parent_selection_bounds(
    const std::vector<core::Uuid>& roots, core::Rect& bounds, bool& has_bounds) const {
  for (const auto& proxy : editor_.frame.scene().manipulation_proxies) {
    if (!proxy.empty_parent || std::ranges::find(roots, proxy.owner) == roots.end() || editor_.session.document().motion_tracking.find(proxy.owner)) continue;
    const auto geometry = empty_parent_geometry(proxy);
    const auto world = core::transformed_bounds(geometry.local_bounds, geometry.world_matrix);
    bounds = has_bounds ? core::united(bounds, world) : world;
    has_bounds = true;
  }
}

bool ProductCanvas::enter_canvas_group(QPointF view) {
  if (node_tool_active_ || corner_tool_active_ || pen_tool_active_ || pencil_tool_active_ ||
      gradient_tool_active_ || text_tool_active_ || artistic_text_tool_active_ ||
      blend_tool_active_ || shape_builder_tool_active_ || point_cloud_tool_active_ || paint_field_tool_active_) return false;
  const auto candidates = canvas_pick_candidates(view);
  auto target = active_nested_edit_target_at(view);
  if (!target || !editor_.session.document().find_group(*target)) {
    if (candidates.empty() || !editor_.session.document().find_group(candidates.front())) return false;
    target = candidates.front();
  }
  if (const auto* group = editor_.session.document().find_group(*target); group && group->composition) {
    const auto result = editor_.artboards.open_artboard(*target);
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return true; }
    canvas_group_.reset();
    last_candidates_.clear();
    status_changed_(QString{});
    frame_item(editor_.session.active_artboard_id());
    update_handle_hover(view);
    changed_();
    return true;
  }
  canvas_group_ = target;
  canvas_group_session_ = editor_.session.document_session_generation();
  (void)editor_.session.set_selection({}, std::nullopt, false);
  last_candidates_.clear();
  status_changed_(QStringLiteral("Editing group: %1. Escape leaves the group.").arg(
      QString::fromStdString(std::string(editor_.session.document().name_of(*canvas_group_)))));
  submit_scene_and_overlays(); changed_();
  return true;
}

bool ProductCanvas::leave_canvas_group() {
  const auto scope = canvas_group_scope();
  if (!scope) return false;
  canvas_group_ = editor_.session.document().parent_of(*scope);
  while (canvas_group_ && !editor_.session.document().find_group(*canvas_group_))
    canvas_group_ = editor_.session.document().parent_of(*canvas_group_);
  (void)editor_.session.set_selection({*scope}, *scope, false);
  last_candidates_.clear();
  status_changed_(canvas_group_ ? QStringLiteral("Editing group: %1. Escape leaves the group.").arg(
      QString::fromStdString(std::string(editor_.session.document().name_of(*canvas_group_)))) : QString{});
  submit_scene_and_overlays(); changed_();
  return true;
}

}  // namespace vecto::ui::windows
