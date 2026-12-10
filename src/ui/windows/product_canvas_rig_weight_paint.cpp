#include "product_canvas.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "vecto/core/rig_weight_mirror.hpp"
#include "vecto/core/rig_symmetry.hpp"
#include "vecto/core/session_commands.hpp"

#include <array>
#include <cmath>

namespace vecto::ui::windows {
namespace {
// Pointer travel (view pixels) that turns a press on a Bone into a stroke.
constexpr double kPickSlop = 4.0;

bool doc_symmetric(const core::Document& document, const core::Uuid& binding) {
  return document.rig_symmetry.pair_of(binding) != nullptr;
}

core::RigWeightPaintMode weight_mode(core::PaintFieldBrushMode mode) noexcept {
  using Mode = core::PaintFieldBrushMode;
  return mode == Mode::erase ? core::RigWeightPaintMode::subtract
      : mode == Mode::blur   ? core::RigWeightPaintMode::smooth
                             : core::RigWeightPaintMode::add;
}
}  // namespace

const core::BendIntent* ProductCanvas::selected_weighted_binding() const {
  const auto& selection = editor_.session.selection();
  if (!selection.primary || selection.ordered.size() != 1) return nullptr;
  const auto* bend = editor_.session.displayed_document().find_bend(*selection.primary);
  return bend && bend->kind == core::DeformerKind::rig_binding && bend->rig_binding.method == core::RigBindingMethod::weighted
      ? bend : nullptr;
}

std::optional<ProductCanvas::RigWeightTarget> ProductCanvas::rig_weight_target() const {
  const auto* bend = selected_weighted_binding();
  if (!bend || bend->rig_binding.route.empty()) return std::nullopt;
  RigWeightTarget target{bend->id, {}, 0};
  if (rig_weight_target_ && rig_weight_target_->binding == bend->id) target = *rig_weight_target_;
  // One past the last Bone picks the Delta Mush mask while Delta Mush is on.
  target.bone = std::min(target.bone, bend->rig_binding.route.size() - (bend->rig_binding.delta_mush ? 0 : 1));
  const auto& weights = bend->rig_binding.weights;
  if (!weights || weights->parts.empty()) target.part.reset();
  else if (!target.part || !weights->part(*target.part)) target.part = weights->parts.front().part;
  return target;
}

void ProductCanvas::set_rig_weight_bone(std::size_t bone) {
  auto target = rig_weight_target();
  if (!target) return;
  target->bone = bone;
  rig_weight_target_ = target;
  submit_scene_and_overlays(); changed_();
}

void ProductCanvas::set_rig_weight_part(const core::Uuid& part) {
  auto target = rig_weight_target();
  if (!target) return;
  target->part = part;
  rig_weight_target_ = target;
  submit_scene_and_overlays(); changed_();
}

bool ProductCanvas::begin_rig_weight_stroke(QPointF view, Qt::KeyboardModifiers modifiers) {
  const auto target = rig_weight_target();
  const auto* bend = selected_weighted_binding();
  if (!target || !bend) return false;
  const auto& doc = editor_.session.displayed_document();
  if (editor_.session.document().effective_lock(target->binding, core::LockScope::full_branch)) {
    status_changed_(QStringLiteral("The Rig Binding is locked"));
    return false;
  }
  if (!bend->rig_binding.weights) {
    status_changed_(QStringLiteral("The binding has no weights; Rebind to weight it"));
    return false;
  }
  PaintFieldGesture gesture;
  gesture.field = target->binding;
  gesture.press_view = view;
  gesture.brush = paint_field_brush();
  gesture.start_radius = gesture.brush.radius;
  gesture.world_units_per_screen_pixel = 1.0 / std::max(1.0e-9, current_projection().scale);
  gesture.radius_adjustment = modifiers.testFlag(Qt::AltModifier);
  begin_paint_pen_pressure(gesture);
  const auto world_matrix = editor_.session.evaluated_document().world_matrix(target->binding);
  const auto inverse = world_matrix ? core::inverse(*world_matrix) : std::nullopt;
  if (!inverse) { status_changed_(QStringLiteral("The Rig Binding has a singular transform")); return false; }
  gesture.inverse_world = *inverse;
  gesture.local_scale = std::sqrt(std::abs(inverse->a * inverse->d - inverse->b * inverse->c));
  if (gesture.radius_adjustment) {
    paint_field_updates_.begin_gesture();
    paint_field_gesture_ = std::move(gesture);
    return true;
  }
  // The stroke edits the topmost bound part under the press.
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  const auto& weights = *bend->rig_binding.weights;
  const core::RigPartWeights* part = nullptr;
  for (const auto* item : editor_.frame.hit_order(world)) {
    const auto picked = editor_.frame.hit_test(*item, world, 3.0 / current_projection().scale);
    if (!picked) continue;
    for (std::optional<core::Uuid> at = item->owner; at && !part && *at != target->binding; at = doc.parent_of(*at))
      part = weights.part(*at);
    // Pinned artwork is painted where it is drawn: its Corner Pins map every dab.
    if (part && (picked->x != world.x || picked->y != world.y)) gesture.weight_pins = editor_.frame.pins_of(*item);
    if (part) break;
  }
  if (!part && target->part) part = weights.part(*target->part);
  if (!part) { status_changed_(QStringLiteral("Start the stroke on the bound artwork")); return false; }
  rig_weight_target_ = RigWeightTarget{target->binding, part->part, target->bone};
  // A press on one of the binding's Bones picks it unless the pointer drags.
  if (const auto bone = bone_at(view))
    for (std::size_t index = 0; index < bend->rig_binding.route.size(); ++index)
      if (bend->rig_binding.route[index].bone == *bone) gesture.pick_bone = index;
  const auto mode = paint_field_mode_for_modifiers(paint_field_base_mode(), modifiers.testFlag(Qt::ShiftModifier),
                                                   modifiers.testFlag(Qt::ControlModifier));
  const auto paint_mode = weight_mode(mode);
  std::optional<std::size_t> same_part_partner;
  // Paired bindings already mirror through Live Symmetry.
  if (rig_weight_mirror_enabled() && !doc_symmetric(doc, target->binding)) {
    auto mirror = core::rig_weight_mirror(doc, bend->rig_binding);
    const auto& route = bend->rig_binding.route;
    const auto partner = target->bone < route.size() ? mirror.partners[target->bone] : std::optional{target->bone};
    if (partner || paint_mode == core::RigWeightPaintMode::smooth) {
      // The mirrored side stays on this part unless only another part has artwork there.
      const auto pressed = gesture.weight_pins.unpin(world);
      const auto rest = pressed ? core::rig_binding_rest_point(editor_.session.evaluated_document(), part->part, *pressed) : std::nullopt;
      const core::RigPartWeights* across = part;
      if (rest) {
        const auto reflected = mirror.reflect(core::transform_point(gesture.inverse_world, *rest));
        if (!core::rig_part_covers(*part, reflected))
          for (const auto& other : weights.parts)
            if (&other != part && core::rig_part_covers(other, reflected)) { across = &other; break; }
      }
      if (across == part) same_part_partner = partner;
      else gesture.mirror_weights.emplace(*across, partner.value_or(target->bone), paint_mode);
      gesture.weight_mirror = std::move(mirror);
    } else {
      status_changed_(QStringLiteral("This Bone has no partner across the mirror line, so only this side paints"));
    }
  }
  gesture.weights.emplace(*part, target->bone, paint_mode, same_part_partner);
  gesture.weight_part = part->part;
  if (!gesture.weights->valid()) {
    status_changed_(QStringLiteral("This part has no weights; Rebind to weight it"));
    return false;
  }
  static constexpr std::array labels{"Paint Weights", "Subtract Weights", "Smooth Weights"};
  if (!editor_.session.begin_transaction(labels[static_cast<std::size_t>(gesture.weights->mode())]).ok) return false;
  paint_field_updates_.begin_gesture();
  gesture.lock_origin = view;
  gesture.axis_lock = modifiers.testFlag(Qt::ShiftModifier) &&
      !modifiers.testFlag(Qt::ControlModifier);  // Shift-drag paints a straight line
  paint_field_gesture_ = std::move(gesture);
  update_paint_field_stroke(view);
  return true;
}

void ProductCanvas::add_rig_weight_sample(QPointF view, double pressure) {
  auto& gesture = *paint_field_gesture_;
  // Dabs land where the part rests under the pointer; a crease skips the sample.
  const auto world = gesture.weight_pins.unpin(current_projection().view_to_world({view.x(), view.y()}));
  const auto& shown = editor_.session.evaluated_document();
  const auto rest_world = world ? core::rig_binding_rest_point(shown, gesture.weight_part, *world) : std::nullopt;
  if (gesture.pick_bone) {
    if (rest_world) gesture.pending_rest.push_back(core::transform_point(gesture.inverse_world, *rest_world));
    if (std::hypot(view.x() - gesture.press_view.x(), view.y() - gesture.press_view.y()) < kPickSlop) return;
    gesture.pick_bone.reset();
  }
  std::vector<core::Point> samples = std::exchange(gesture.pending_rest, {});
  if (rest_world && samples.empty()) samples.push_back(core::transform_point(gesture.inverse_world, *rest_world));
  const auto& brush = gesture.brush;
  const double radius = brush.radius * gesture.local_scale;
  const double spacing = std::max(1.0e-6, radius * 0.2);
  const auto dab = [&](core::Point at, double value) {
    const double s = brush.pressure_size ? std::max(0.05, value) : 1.0;
    core::RigWeightDab stamp{at, radius * s, brush.hardness, brush.strength * (brush.pressure_strength ? value : 1.0), brush.flow};
    gesture.weights->dab(stamp);
    if (!gesture.weight_mirror) return;
    stamp.center = gesture.weight_mirror->reflect(at);
    if (gesture.mirror_weights) gesture.mirror_weights->dab(stamp);
    else gesture.weights->mirror_dab(stamp);
  };
  for (const auto& local : samples) {
    // Dabs are spaced along the path in rest space, so fast moves stay continuous.
    if (!gesture.last_local) {
      dab(local, pressure);
    } else {
      const auto from = *gesture.last_local;
      const double length = std::hypot(local.x - from.x, local.y - from.y);
      double at = spacing - gesture.carry;
      if (at > length) {
        gesture.carry += length;
      } else {
        for (; at <= length; at += spacing) {
          const double t = length > 0.0 ? at / length : 1.0;
          dab({from.x + (local.x - from.x) * t, from.y + (local.y - from.y) * t},
              gesture.last_pressure + (pressure - gesture.last_pressure) * t);
        }
        gesture.carry = length - (at - spacing);
      }
    }
    gesture.last_local = local;
    gesture.last_pressure = pressure;
  }
  if (samples.empty()) return;
  // The part across streams first, so one evaluation shows both.
  auto result = gesture.mirror_weights
      ? editor_.drawing_layers.stream_rig_weights(gesture.field, gesture.mirror_weights->result(), false)
      : core::ActionResult{true, {}};
  if (result.ok) result = editor_.drawing_layers.stream_rig_weights(gesture.field, gesture.weights->result());
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    cancel_paint_field_stroke();
    return;
  }
  submit_scene_and_overlays();
}

void ProductCanvas::finish_rig_weight_stroke() {
  auto& gesture = *paint_field_gesture_;
  if (gesture.pick_bone) {
    // A click on a Bone picks it for painting; nothing was painted.
    (void)editor_.session.cancel_transaction();
    rig_weight_target_ = RigWeightTarget{gesture.field, gesture.weight_part, *gesture.pick_bone};
    status_changed_(QStringLiteral("Painting the picked Bone's weight"));
    return;
  }
  auto result = gesture.mirror_weights
      ? editor_.drawing_layers.stream_rig_weights(gesture.field, gesture.mirror_weights->result(), false)
      : core::ActionResult{true, {}};
  if (result.ok) result = editor_.drawing_layers.stream_rig_weights(gesture.field, gesture.weights->result());
  if (result.ok) result = editor_.session.commit_transaction();
  else (void)editor_.session.cancel_transaction();
  if (!result.ok) failed_(QString::fromStdString(result.message));
}

void ProductCanvas::append_rig_weight_mirror_overlay(renderer::CanvasOverlay& overlay) const {
  if (!paint_field_tool_active_ || !rig_weight_mirror_enabled()) return;
  const auto target = rig_weight_target();
  const auto* bend = selected_weighted_binding();
  if (!target || !bend) return;
  const auto& shown = editor_.session.evaluated_document();
  const auto binding_world = shown.world_matrix(target->binding);
  if (!binding_world) return;
  const auto mirror = core::rig_weight_mirror(editor_.session.displayed_document(), bend->rig_binding);
  // The dashed mirror line, across the whole view.
  const auto projection = current_projection();
  const auto corner = projection.view_to_world({0, 0}), far_corner = projection.view_to_world({double(width()), double(height())});
  const double reach = std::hypot(far_corner.x - corner.x, far_corner.y - corner.y) * 2;
  const auto base = core::transform_point(*binding_world, {mirror.axis, 0});
  const auto along = core::transform_point(*binding_world, {mirror.axis, 1});
  const double dx = along.x - base.x, dy = along.y - base.y, length = std::hypot(dx, dy);
  if (length > 0) {
    const core::Point unit{dx / length, dy / length};
    overlay.rig_mirror_line = std::array{core::Point{base.x - unit.x * reach, base.y - unit.y * reach},
                                         core::Point{base.x + unit.x * reach, base.y + unit.y * reach}};
  }
  // The second brush, where this one's dabs land on the other side.
  if (!pointer_view_ || !target->part || doc_symmetric(editor_.session.document(), target->binding)) return;
  const auto world = projection.view_to_world({pointer_view_->x(), pointer_view_->y()});
  const auto rest = core::rig_binding_rest_point(shown, *target->part, world);
  const auto back = core::inverse(*binding_world);
  if (!rest || !back) return;
  const auto reflected = mirror.reflect(core::transform_point(*back, *rest));
  auto across = target->part;
  const auto* weights = bend->rig_binding.weights.get();
  const auto* own = weights ? weights->part(*target->part) : nullptr;
  if (own && !core::rig_part_covers(*own, reflected))
    for (const auto& other : weights->parts)
      if (core::rig_part_covers(other, reflected)) { across = other.part; break; }
  const auto posed = core::rig_weight_posed_point(shown, target->binding, *across, reflected);
  if (!posed) return;
  constexpr int kSegments = 64;
  const double radius = paint_field_brush().radius;
  overlay.rig_mirror_brush.reserve(kSegments + 1);
  for (int index = 0; index <= kSegments; ++index) {
    const double angle = double(index) / kSegments * 6.283185307179586;
    overlay.rig_mirror_brush.push_back({posed->x + std::cos(angle) * radius, posed->y + std::sin(angle) * radius});
  }
}
}  // namespace vecto::ui::windows
