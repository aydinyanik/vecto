#include "product_canvas.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "../../renderer/skia_paint_backdrop.hpp"
#include "../../renderer/skia_paint_mix_gpu.hpp"
#include "vecto/core/paint_brush_dabs.hpp"
#include "vecto/core/paint_items_below.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/rig_binding.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>

namespace vecto::ui::windows {
namespace {
// How much of the snapshot one dab of Reconstruct brushes back at full coverage.
constexpr double kLiquifyRestoreFlow = .3;
}  // namespace

// Inside a Drawing Layer the stroke targets the corresponding Paint Layer of
// the drawing exposed at the current frame.
const core::PaintLayerIntent* ProductCanvas::selected_paint_layer() const {
  if (!editor_.session.selection().primary || editor_.session.selection().ordered.size() != 1) return nullptr;
  const auto target = editor_.drawing_layers.exposed_paint_target(*editor_.session.selection().primary);
  return target ? editor_.session.displayed_document().raster.find_paint_layer(*target) : nullptr;
}

bool ProductCanvas::sync_paint_rest_pose() {
  std::vector<core::Uuid> rest;
  if (paint_field_tool_active_ && paint_brush_auto_create_layer_ && !paint_field_brush().paint_through_pose)
    if (const auto* layer = selected_paint_layer()) rest = core::rig_bindings_over(editor_.session.document(), layer->id);
  if (paint_rest_bindings_ == rest) return false;
  paint_rest_bindings_ = rest;
  editor_.evaluation.set_rest_bindings(std::move(rest));
  return true;
}

bool ProductCanvas::paint_layer_selected() const {
  if (selected_paint_layer()) return true;
  if (editor_.session.selection().ordered.size() != 1) return false;
  // A Drawing Layer also paints where the frame shows no drawing (Auto-create Cel makes a
  // Paint Layer cel); a vector cel or a tween in-between has nothing to paint.
  const auto& document = editor_.session.document();
  return std::ranges::any_of(editor_.drawing_layers.selected_drawing_layers(), [&](const core::Uuid& layer) {
    const auto* group = document.find_group(layer);
    return group && group->drawing_sheet && core::shown_drawing(*group->drawing_sheet, editor_.timeline.current_frame()).text().empty();
  });
}

// The shared Paint tool paints a selected Paint Layer's pixels with the session
// brush; an active Brushes preset supplies its tip, shape, spacing, dynamics,
// taper and color variation (PaintBrushDabber).
bool ProductCanvas::begin_paint_layer_stroke(QPointF view, Qt::KeyboardModifiers modifiers) {
  const bool radius_adjustment = modifiers.testFlag(Qt::AltModifier);
  const auto brush = paint_field_brush();
  // Quick Mask strokes edit the selection only, committed on release. There
  // Ctrl paints the inverted brush color (select <-> deselect) instead of erasing.
  const bool quick_mask = !radius_adjustment && quick_mask_painting();
  const bool invert_mask = quick_mask && modifiers.testFlag(Qt::ControlModifier) &&
      !modifiers.testFlag(Qt::ShiftModifier) && paint_layer_base_mode() == core::PaintStrokeMode::paint;
  const auto mode = invert_mask ? core::PaintStrokeMode::paint : paint_layer_mode_for_modifiers(paint_layer_base_mode(),
      modifiers.testFlag(Qt::ShiftModifier), modifiers.testFlag(Qt::ControlModifier));
  const auto reject = [&](const QString& message) {
    if (!radius_adjustment) (void)editor_.session.cancel_transaction();
    status_changed_(message);
    return false;
  };
  const bool liquifying = !radius_adjustment && mode == core::PaintStrokeMode::liquify;
  const bool healing = !radius_adjustment && mode == core::PaintStrokeMode::heal;
  if (!radius_adjustment && !quick_mask && pending_heal_) {
    if (const auto* selected = selected_paint_layer()) {
      const auto& healing_layer = pending_heal_->run.layer;
      bool needs_heal_result = selected->id == healing_layer;
      if (brush.paint_on != PaintOn::selected) {
        const auto sublayers = editor_.paint_layers.drawing_sublayers(selected->id);
        if (sublayers.lines != sublayers.areas) {
          const auto target = brush.paint_on == PaintOn::areas ? sublayers.areas : sublayers.lines;
          needs_heal_result = target == healing_layer ||
              (brush.paint_on == PaintOn::both && !healing && sublayers.areas == healing_layer);
        }
      }
      // Only strokes writing this layer need its full-resolution heal first. A new
      // heal replaces pending_heal_ when it commits, so it always settles the old one.
      if (needs_heal_result || healing) settle_pending_heal();
    }
  }
  const auto generation = editor_.frame.scene().generation;
  // A selected Paint Field is painted through a raster of its values; the brush
  // color is ignored, its coverage is the value.
  const auto* paint_field = quick_mask ? nullptr : selected_paint_field();
  if (paint_field && (liquifying || healing)) {
    status_changed_(liquifying ? QStringLiteral("Liquify works on Paint Layers, not on Paint Fields")
                               : QStringLiteral("Spot Healing works on Paint Layers, not on Paint Fields"));
    return false;
  }
  if (healing && quick_mask) {
    status_changed_(QStringLiteral("Spot Healing works on Paint Layers, not on Quick Mask"));
    return false;
  }
  const auto liquify_tool = paint_liquify_tool_for_control(brush.liquify_tool, modifiers.testFlag(Qt::ControlModifier));
  std::shared_ptr<const core::PaintTileMap> restore_tiles;
  if (liquifying && quick_mask) {
    status_changed_(QStringLiteral("Liquify works on Paint Layers, not on Quick Mask"));
    return false;
  }
  // Liquify runs on the GPU only.
  if (liquifying && !renderer::paint_mix_gpu()) {
    status_changed_(QStringLiteral("Liquify needs the GPU, which is unavailable"));
    return false;
  }
  std::optional<core::Point> clone_offset;
  if (!radius_adjustment && mode == core::PaintStrokeMode::clone) {
    clone_offset = clone_stamp_offset(current_projection().view_to_world({view.x(), view.y()}));
    if (!clone_offset) {
      status_changed_(QStringLiteral("Alt-click to set the Clone Stamp source"));
      return false;
    }
  }
  if (!radius_adjustment && paint_field) {
    const auto started = editor_.session.begin_transaction("Paint Field");
    if (!started.ok) {
      status_changed_(QString::fromStdString(started.message));
      return false;
    }
  } else if (!radius_adjustment && !quick_mask) {
    const auto started = editor_.paint_layers.begin_paint_layer_stroke(kPaintLayerModeActions[static_cast<std::size_t>(mode)]);
    if (!started.ok) {
      status_changed_(QString::fromStdString(started.message));
      return false;
    }
  }
  PaintFieldGesture gesture;
  gesture.quick_mask = quick_mask;
  const auto* layer = quick_mask ? editor_.session.displayed_document().raster.find_paint_layer(*editor_.paint_layers.pixel_selection_target())
                     : paint_field ? nullptr : selected_paint_layer();
  // Paint On: a drawing's Lines or Color sublayer, or both (the Color layer
  // follows the same dabs in a second worker).
  const core::PaintLayerIntent* companion = nullptr;
  if (layer && !quick_mask && brush.paint_on != PaintOn::selected) {
    const auto sublayers = editor_.paint_layers.drawing_sublayers(layer->id);
    if (sublayers.lines != sublayers.areas) {
      const auto& displayed = editor_.session.displayed_document();
      layer = displayed.raster.find_paint_layer(brush.paint_on == PaintOn::areas ? sublayers.areas : sublayers.lines);
      // A heal is worked out from one picture: it heals the first of the two only.
      if (brush.paint_on == PaintOn::both && !healing) companion = displayed.raster.find_paint_layer(sublayers.areas);
    }
  }
  const auto* authored = layer ? editor_.session.document().raster.find_paint_layer(layer->id) : nullptr;
  if (!radius_adjustment && paint_field) {
    const auto id = paint_field->id;
    const auto world = editor_.session.displayed_document().world_matrix(id);
    const auto inverse = world ? core::inverse(*world) : std::nullopt;
    const auto* field = editor_.session.document().find_field(id);
    if (!inverse || !field || !canvas_visible(editor_.session.displayed_document(), id) ||
        editor_.session.document().effective_lock(id, core::LockScope::full_branch))
      return reject(QStringLiteral("The selected Paint Field is hidden, locked or cannot be inverted"));
    gesture.field = id;
    gesture.inverse_world = *inverse;
    gesture.to_world = {world->a, world->b, world->c, world->d};
    // One raster pixel per grid cell of about one screen pixel at this zoom.
    const double local_to_world = std::sqrt(std::abs(world->a * world->d - world->b * world->c));
    gesture.field_raster = true;
    gesture.field_level = core::paint_field_raster_level(current_projection().scale * local_to_world);
    gesture.density = 1.0 / core::paint_field_cell_size(gesture.field_level);
    gesture.field_grid = field->paint_grid;
    gesture.field_before = paint_field_raster_source(*field, gesture.field_level, *inverse);
  } else if (!radius_adjustment) {
    if (!layer) return reject(QStringLiteral("The exposed drawing has no Paint Layer"));
    const auto id = layer->id;
    const auto world = editor_.session.displayed_document().world_matrix(id);
    const auto inverse = world ? core::inverse(*world) : std::nullopt;
    if (!inverse || !authored || !canvas_visible(editor_.session.displayed_document(), id) ||
        editor_.session.document().effective_lock(id, core::LockScope::full_branch)) {
      return reject(QStringLiteral("The selected Paint Layer is hidden, locked or cannot be inverted"));
    }
    // Indexed Color layers take fills and the eraser; brushes would mix colors.
    if (authored->indexed && mode != core::PaintStrokeMode::erase && !quick_mask)
      return reject(QStringLiteral("This layer uses Indexed Color: use the Fill tool or the eraser, or Flatten Indexed Color to paint freely"));
    // Protect Alpha keeps every pixel's transparency, which is all the eraser changes.
    if (mode == core::PaintStrokeMode::erase && !quick_mask && editor_.session.document().paint_alpha_protected(id))
      return reject(QStringLiteral("Protect Alpha is on: the eraser cannot change this layer's transparency. Press / to turn it off"));
    // A Pattern layer's wrapped storage has no GPU path.
    if (liquifying && core::paint_layer_pattern_wrap(editor_.session.displayed_document(), id))
      return reject(QStringLiteral("Liquify does not work inside a Pattern"));
    if (healing && core::paint_layer_pattern_wrap(editor_.session.displayed_document(), id))
      return reject(QStringLiteral("Spot Healing does not work inside a Pattern"));
    if (liquifying && liquify_tool == core::PaintLiquifyTool::reconstruct) {
      auto reconstruct = editor_.paint_layers.liquify_reconstruct(id, authored->tiles);
      if (!reconstruct.snapshot && !reconstruct.unwinds)
        return reject(QStringLiteral("Nothing to restore: Liquify started over after another edit. Take a Snapshot to keep a state to return to"));
      restore_tiles = std::move(reconstruct.snapshot);
    }
    gesture.field = id;
    gesture.inverse_world = *inverse;
    gesture.to_world = {world->a, world->b, world->c, world->d};
    gesture.density = authored->density;
  }
  gesture.press_view = view;
  gesture.brush = brush;
  gesture.start_radius = gesture.brush.radius;
  gesture.world_units_per_screen_pixel = 1.0 / std::max(1.0e-9, current_projection().scale);
  gesture.radius_adjustment = radius_adjustment;
  gesture.clone_sample = radius_adjustment && mode == core::PaintStrokeMode::clone;
  gesture.color_sample = radius_adjustment && mode == core::PaintStrokeMode::paint && !paint_field && !quick_mask;
  gesture.clone_offset = clone_offset;
  paint_field_updates_.begin_gesture();
  if (!gesture.radius_adjustment) {
    auto brush_color = gesture.brush.color;
    // Mask coverage is the luminance of the stored sRGB bytes, so inverting in
    // sRGB gives exactly the opposite coverage.
    if (invert_mask) {
      brush_color = core::color_in_space(brush_color, core::ColorSpace::srgb);
      brush_color.red = 1.0 - brush_color.red;
      brush_color.green = 1.0 - brush_color.green;
      brush_color.blue = 1.0 - brush_color.blue;
    }
    // A Paint Field's value is the coverage alone: it paints white.
    if (gesture.field_raster) brush_color = core::Color{1.0, 1.0, 1.0, 1.0};
    const auto color = core::color_in_space(brush_color, core::ColorSpace::linear_srgb);
    core::PaintBrushSession session;
    session.radius = gesture.brush.radius;
    session.hardness = gesture.brush.hardness;
    // Strength alone sets how far Liquify moves paint: Flow would scale the same thing.
    // Brushing a snapshot back builds up gradually, so a pass can stop partway.
    // Spot Healing replaces what the stroke covers, so its coverage has no build-up.
    session.flow = restore_tiles ? kLiquifyRestoreFlow : liquifying || healing ? 1.0 : gesture.brush.flow;
    session.pressure_size = gesture.brush.pressure_size;
    session.pressure_strength = gesture.brush.pressure_strength;
    session.aliased = gesture.brush.aliased && !liquifying && !healing;
    session.feedback = (mode != core::PaintStrokeMode::paint && mode != core::PaintStrokeMode::erase) ||
        (mode == core::PaintStrokeMode::paint && core::paint_brush_mixes(editor_.pencil.drawing_brush()));
    const bool control = modifiers.testFlag(Qt::ControlModifier);
    session.contact_steps = mode == core::PaintStrokeMode::smudge || (liquifying && core::paint_liquify_follows_travel(liquify_tool));
    session.color = {static_cast<float>(color.red), static_cast<float>(color.green),
                     static_cast<float>(color.blue), static_cast<float>(color.alpha)};
    session.density = gesture.density;
    session.inverse_world = gesture.inverse_world;
    session.world_per_screen_pixel = gesture.world_units_per_screen_pixel;
    // A fresh seed per stroke serves presets that randomize every stroke.
    const auto seed = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    // Liquify moves paint with the plain round tip, whichever preset is active.
    gesture.dabber = std::make_unique<core::PaintBrushDabber>(session, liquifying || healing ? std::nullopt : editor_.pencil.drawing_brush(), seed);
    auto settings = gesture.dabber->stroke_settings(restore_tiles ? core::PaintStrokeMode::clone : mode, gesture.brush.strength);
    settings.restore_tiles = restore_tiles;
    if (const auto* mask = editor_.paint_layers.pixel_selection_for(gesture.field); mask && !quick_mask) settings.selection = *mask;
    if (!quick_mask && !gesture.field_raster) {
      settings.wrap = core::paint_layer_pattern_wrap(editor_.session.displayed_document(), gesture.field);
      settings.protect_alpha = editor_.session.document().paint_alpha_protected(gesture.field);
    }
    // Blur Size is in document units, like the brush radius.
    const auto& inv = gesture.inverse_world;
    settings.blur_radius = gesture.brush.blur_size * gesture.density * std::sqrt(std::abs(inv.a * inv.d - inv.b * inv.c));
    settings.range = gesture.brush.tonal_range;
    settings.build_up = gesture.brush.build_up;
    settings.heal.type = gesture.brush.heal_type;
    settings.heal.blend = gesture.brush.heal_blend;
    settings.heal.diffusion = static_cast<int>(std::lround(gesture.brush.heal_diffusion));
    if (clone_offset) {
      // The same world offset always rounds to the same pixels, so Aligned strokes meet exactly.
      settings.clone_offset = {std::llround((inv.a * clone_offset->x + inv.c * clone_offset->y) * gesture.density),
                               std::llround((inv.b * clone_offset->x + inv.d * clone_offset->y) * gesture.density)};
      if (gesture.brush.clone_aligned) clone_stamp_source_->offset = clone_offset;
    }
    if (gesture.brush.sample_all_layers && !quick_mask && !gesture.field_raster && !restore_tiles &&
        core::paint_stroke_samples(settings)) {
      settings.backdrop = paint_backdrop(gesture.field, gesture.inverse_world, gesture.density, generation);
      // The layer's own opacity and blend mode at the current frame.
      if (const auto* object = editor_.session.displayed_document().object_of(gesture.field)) {
        settings.layer_opacity = static_cast<float>(object->opacity);
        settings.layer_blend = object->blend_mode;
      }
      settings.layer_blend_space = editor_.session.displayed_document().color.blend_mode_space();
    }
    // Mixing brushes, Smudge and Liquify paint on the GPU when it holds 16-bit paint exactly.
    const bool warping = liquifying && !restore_tiles;
    if ((settings.mode == core::PaintStrokeMode::paint && settings.mixing) || settings.mode == core::PaintStrokeMode::smudge ||
        warping) {
      settings.mix_gpu = renderer::paint_mix_gpu();
      // The canvas draws the stroke from the GPU. Quick Mask shows its tiles as an
      // overlay, and indexed layers map each streamed tile's bytes onto entries.
      // Smudge and Liquify read their tiles back as they go, so the layer's pixels stay
      // current for everything that draws them, whichever path that takes.
      settings.mix_gpu_display = settings.mode == core::PaintStrokeMode::paint && !quick_mask && !gesture.field_raster &&
                                 !authored->indexed;
    }
    if (liquifying) gesture.liquify_hold = !core::paint_liquify_follows_travel(liquify_tool);
    if (warping) {
      settings.liquify_tool = liquify_tool;
      settings.liquify_reverse = control;
      settings.liquify = editor_.paint_layers.liquify_session(gesture.field, authored->tiles);
    } else if (!radius_adjustment) {
      // Any other stroke ends the sessions: their fields no longer match the pixels.
      editor_.paint_layers.clear_liquify_sessions();
    }
    // The worker's publication callback runs on its thread: hop to the UI thread.
    const auto pixels = [&](const core::PaintLayerIntent& value) {
      return value.indexed ? editor_.paint_layers.paint_layer_pixels(value.id).value_or(core::PaintTileMap{}) : value.tiles;
    };
    last_heal_.reset();
    if (healing) {
      gesture.heal = true;
      gesture.heal_base = authored->tiles;
      gesture.heal_settings = settings;
      gesture.heal_format = authored->format;
    }
    gesture.raster = std::make_unique<core::PaintStrokeWorker>(
        gesture.field_raster ? gesture.field_before : quick_mask ? quick_mask_tiles(authored->id) : pixels(*authored),
        gesture.field_raster ? core::PaintPixelFormat::rgba16f : quick_mask ? core::PaintPixelFormat::rgba8 : authored->format,
        settings, [this] {
      QMetaObject::invokeMethod(this, [this] { pull_paint_layer_stroke(); }, Qt::QueuedConnection);
    });
    // The same dabs fit the companion only on the same pixel grid.
    const auto* companion_authored = companion ? editor_.session.document().raster.find_paint_layer(companion->id) : nullptr;
    // Brushing a snapshot back needs one for the companion too.
    const auto companion_restore = restore_tiles && companion_authored
        ? editor_.paint_layers.liquify_reconstruct(companion->id, companion_authored->tiles).snapshot : nullptr;
    if (companion_authored && (!restore_tiles || companion_restore) && (!companion_authored->indexed || mode == core::PaintStrokeMode::erase) &&
        companion_authored->density == authored->density &&
        editor_.session.displayed_document().world_matrix(companion->id) == editor_.session.displayed_document().world_matrix(gesture.field) &&
        !editor_.session.document().effective_lock(companion->id, core::LockScope::full_branch)) {
      auto companion_settings = settings;
      if (warping) companion_settings.liquify = editor_.paint_layers.liquify_session(companion->id, companion_authored->tiles);
      companion_settings.restore_tiles = companion_restore;
      companion_settings.protect_alpha = editor_.session.document().paint_alpha_protected(companion->id);
      companion_settings.selection.reset();
      if (const auto* mask = editor_.paint_layers.pixel_selection_for(companion->id)) companion_settings.selection = *mask;
      gesture.companion_field = companion->id;
      gesture.companion = std::make_unique<core::PaintStrokeWorker>(pixels(*companion_authored), companion_authored->format,
          companion_settings, [this] {
            QMetaObject::invokeMethod(this, [this] { pull_paint_layer_stroke(); }, Qt::QueuedConnection);
          });
    }
    begin_paint_pen_pressure(gesture);
  }
  // Shift locks the drag to an axis and, outside Liquify, joins the click to the last stroke.
  gesture.lock_origin = view;
  gesture.mode = mode;
  gesture.axis_lock = !radius_adjustment && modifiers.testFlag(Qt::ShiftModifier) &&
      !modifiers.testFlag(Qt::ControlModifier);
  paint_field_gesture_ = std::move(gesture);
  if (paint_field_gesture_->axis_lock && !liquifying) join_paint_line(view);
  update_paint_field_stroke(view);
  if (paint_field_gesture_ && paint_field_gesture_->liquify_hold) paint_field_flow_timer_.start();
  return true;
}

// The layers a Liquify stroke would change now, as begin_paint_layer_stroke picks them.
std::vector<core::Uuid> ProductCanvas::liquify_layers() const {
  const auto* layer = selected_paint_layer();
  if (!layer) return {};
  const auto on = paint_field_brush().paint_on;
  if (on == PaintOn::selected) return {layer->id};
  const auto sublayers = editor_.paint_layers.drawing_sublayers(layer->id);
  if (sublayers.lines == sublayers.areas) return {layer->id};
  if (on == PaintOn::both) return {sublayers.lines, sublayers.areas};
  return {on == PaintOn::areas ? sublayers.areas : sublayers.lines};
}

bool ProductCanvas::has_liquify_snapshot() const {
  return std::ranges::any_of(liquify_layers(), [&](const core::Uuid& id) { return editor_.paint_layers.has_liquify_snapshot(id); });
}

void ProductCanvas::take_liquify_snapshot() {
  const auto& document = editor_.session.document();
  for (const auto& id : liquify_layers())
    if (const auto* layer = document.raster.find_paint_layer(id)) editor_.paint_layers.set_liquify_snapshot(id, layer->tiles);
  scale_notice_->withdraw_liquify_snapshot();
  status_changed_(QStringLiteral("Snapshot taken: Reconstruct returns to it"));
  if (paint_field_brush_changed()) paint_field_brush_changed()();
}

void ProductCanvas::clear_liquify_snapshot() {
  for (const auto& id : liquify_layers()) editor_.paint_layers.clear_liquify_snapshot(id);
  status_changed_(QStringLiteral("Snapshot cleared"));
  if (paint_field_brush_changed()) paint_field_brush_changed()();
}

// Asks once each time Liquify comes to a layer with no snapshot. The pixels are
// held from the moment of asking, so answering after a first stroke still keeps
// the picture from before it. Holding them costs only the tiles later edits replace.
void ProductCanvas::sync_liquify_snapshot_question() {
  if (paint_field_gesture_) return;
  const auto layers = paint_brush_tool_active() && paint_layer_base_mode() == core::PaintStrokeMode::liquify
      ? liquify_layers() : std::vector<core::Uuid>{};
  if (layers == liquify_asked_layers_) return;
  liquify_asked_layers_ = layers;
  scale_notice_->withdraw_liquify_snapshot();
  const auto& document = editor_.session.document();
  std::vector<std::pair<core::Uuid, core::PaintTileMap>> pending;
  for (const auto& id : layers) {
    const auto* layer = document.raster.find_paint_layer(id);
    if (!layer || layer->indexed || core::paint_layer_pattern_wrap(editor_.session.displayed_document(), id)) return;
    if (editor_.paint_layers.has_liquify_snapshot(id)) return;
    pending.emplace_back(id, layer->tiles);
  }
  if (pending.empty()) return;
  scale_notice_->ask_liquify_snapshot([this, pending = std::move(pending)] {
    for (const auto& [id, pixels] : pending) editor_.paint_layers.set_liquify_snapshot(id, pixels);
    status_changed_(QStringLiteral("Snapshot taken: Reconstruct returns to it"));
    if (paint_field_brush_changed()) paint_field_brush_changed()();
  });
}

std::optional<core::Point> ProductCanvas::clone_stamp_offset(core::Point at) const {
  const auto& source = clone_stamp_source_;
  if (!source || source->session != editor_.session.document_session_generation()) return std::nullopt;
  if (paint_field_brush().clone_aligned && source->offset) return source->offset;
  return core::Point{source->point.x - at.x, source->point.y - at.y};
}

void ProductCanvas::clear_tool_pointer() {
  if (!pointer_view_) return;
  pointer_view_.reset();
  submit_scene_and_overlays();
}

void ProductCanvas::set_clone_stamp_source(QPointF view) {
  clone_stamp_source_ = CloneStampSource{current_projection().view_to_world({view.x(), view.y()}), std::nullopt,
                                         editor_.session.document_session_generation()};
  status_changed_(QStringLiteral("Clone Stamp source set: paint to clone from it"));
}

// The source marker, and on hover what the next stroke would lay down, clipped to
// the brush. A stroke hides the preview: its pixels show the real result.
void ProductCanvas::append_clone_stamp_overlay(renderer::CanvasOverlay& overlay, core::Point center, double radius) const {
  const auto offset = paint_field_gesture_ && paint_field_gesture_->clone_offset ? paint_field_gesture_->clone_offset
      : !paint_field_gesture_ && paint_layer_base_mode() == core::PaintStrokeMode::clone ? clone_stamp_offset(center)
      : std::nullopt;
  if (!offset) return;
  renderer::CloneStampOverlay stamp;
  stamp.source = {center.x + offset->x, center.y + offset->y};
  stamp.center = center;
  stamp.radius = radius;
  stamp.opacity = paint_field_brush().clone_overlay;
  // While Alt samples, the marker alone keeps the current source in view. So does an Overlay of 0.
  const auto* layer = paint_field_gesture_ || clone_stamp_alt_ || stamp.opacity <= 0.0 ? nullptr : selected_paint_layer();
  if (layer) {
    const auto& items = editor_.frame.scene().items.view();
    const auto add = [&](const core::DrawItem& item) {
      if (!item.paint_raster && !item.image_pixels) return;
      stamp.rasters.push_back({item.owner, item.source, item.image_key, item.image_pixels, item.paint_raster,
                               item.raster_warp, item.local_bounds, item.world_matrix});
    };
    if (paint_field_brush().sample_all_layers) {
      const auto below = core::paint_items_below(editor_.session.displayed_document(), items, layer->id, editor_.session.selection().primary);
      for (std::size_t index = 0; index < below && index < items.size(); ++index) add(items[index]);
    }
    for (const auto& item : items)
      if (item.paint_raster && (item.owner == layer->id || item.source == layer->id)) add(item);
  }
  overlay.clone_stamp = std::move(stamp);
}

std::shared_ptr<const core::PaintBackdrop> ProductCanvas::paint_backdrop(
    const core::Uuid& layer, const core::AffineTransform& inverse_world, double density, std::uint64_t generation) {
  const auto& m = inverse_world;
  const core::AffineTransform to_pixel{m.a * density, m.b * density, m.c * density,
                                       m.d * density, m.tx * density, m.ty * density};
  if (paint_backdrop_ && paint_backdrop_->layer == layer && paint_backdrop_->to_pixel == to_pixel &&
      paint_backdrop_->generation == generation)
    return paint_backdrop_->backdrop;
  paint_backdrop_.reset();
  // The scene is shared, not copied: items below the layer are cut out on the
  // stroke worker when it first needs a tile.
  auto scene = std::make_shared<const core::EvaluatedScene>(editor_.frame.scene());
  const auto count = core::paint_items_below(editor_.session.displayed_document(), scene->items.view(), layer, editor_.session.selection().primary);
  if (count == 0) return nullptr;
  auto backdrop = std::make_shared<const core::PaintBackdrop>(renderer::paint_backdrop_renderer(std::move(scene), count, to_pixel));
  paint_backdrop_ = PaintBackdropCache{layer, to_pixel, generation, backdrop};
  return backdrop;
}

void ProductCanvas::schedule_paint_refine() {
  const auto metrics=presenter_.metrics();
  const bool pending = metrics.paint_refine_pending || metrics.particle_count_pending || metrics.overlay_refine_pending;
  if (!pending || paint_refine_scheduled_) return;
  paint_refine_scheduled_ = true;
  QTimer::singleShot(0, this, [this] {
    paint_refine_scheduled_ = false;
    submit_scene_and_overlays(false);
  });
}

void ProductCanvas::pull_paint_layer_stroke() {
  if (!paint_field_gesture_ || !paint_field_gesture_->raster) return;
  if (paint_field_gesture_->companion)
    if (auto companion = paint_field_gesture_->companion->take_published()) {
      const auto streamed = stream_stroke_tiles(paint_field_gesture_->companion_field, std::move(*companion), false);
      if (!streamed.ok) { failed_(QString::fromStdString(streamed.message)); cancel_paint_field_stroke(); return; }
    }
  const auto trace_start = std::chrono::steady_clock::now();
  auto tiles = paint_field_gesture_->raster->take_published();
  if (!tiles) { submit_scene_and_overlays(); return; }
  const auto trace_count = tiles->size();
  const auto result = stream_stroke_tiles(paint_field_gesture_->field, std::move(*tiles), paint_field_gesture_->quick_mask);
  const double trace_tiles = core::paint_trace_since(trace_start);
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    cancel_paint_field_stroke();
    return;
  }
  submit_scene_and_overlays();
  VECTO_PAINT_TRACE("UI pull: %zu tiles, show tiles %.1f ms, total %.1f ms", trace_count, trace_tiles,
                    core::paint_trace_since(trace_start));
}

}  // namespace vecto::ui::windows
