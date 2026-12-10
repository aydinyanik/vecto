// The Move tool's transform box on a Transform FX or a Transform node (transform_box.hpp). A
// selected Transform FX (in an FX stack or as an FX node of an object graph) shows it in the
// Handles mode; a Transform node shows it while the Node Graphs panel views the node. Dragging
// inside the box moves Position, the corners and sides set Scale, the rotate handle Rotation and
// the pivot Pivot X/Y. FX edits go through the FX stack's command, node edits through the node
// inspector's, so keys, Auto Key, undo and multi-editing follow those paths.
#include "product_canvas.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/raster_transform.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/snapping.hpp"

#include <cmath>
#include <numbers>
#include <string_view>

namespace vecto::ui::windows {
namespace {

constexpr std::string_view kFxPositionX = "transform.position_x";
constexpr std::string_view kFxPositionY = "transform.position_y";
constexpr std::string_view kFxRotation = "transform.rotation";
constexpr std::string_view kFxScaleX = "transform.scale_x";
constexpr std::string_view kFxScaleY = "transform.scale_y";
constexpr std::string_view kFxPivotX = "transform.pivot_x";
constexpr std::string_view kFxPivotY = "transform.pivot_y";

// One number of the box, by the FX field and the node field that hold it.
struct BoxField final {
  std::string_view effect, node;
  double TransformBoxValues::*member;
};
constexpr std::array kBoxFields{
    BoxField{kFxPositionX, core::kGraphTransformPositionX, &TransformBoxValues::position_x},
    BoxField{kFxPositionY, core::kGraphTransformPositionY, &TransformBoxValues::position_y},
    BoxField{kFxRotation, core::kGraphTransformRotation, &TransformBoxValues::rotation},
    BoxField{kFxScaleX, core::kGraphTransformScaleX, &TransformBoxValues::scale_x},
    BoxField{kFxScaleY, core::kGraphTransformScaleY, &TransformBoxValues::scale_y},
    BoxField{kFxPivotX, core::kGraphTransformPivotX, &TransformBoxValues::pivot_x},
    BoxField{kFxPivotY, core::kGraphTransformPivotY, &TransformBoxValues::pivot_y},
};
enum Field : std::size_t { position_x, position_y, rotation, scale_x, scale_y, pivot_x, pivot_y };

// The fields a drag of `part` writes, which its keys and Reset address. Resizing and moving the
// pivot compensate Position, as the object pivot does.
std::vector<std::size_t> part_fields(TransformBoxPart part, bool uniform) {
  if (transform_box_resizes(part)) {
    std::vector<std::size_t> fields{Field::scale_x};
    if (!uniform) fields.push_back(Field::scale_y);
    fields.push_back(Field::position_x);
    fields.push_back(Field::position_y);
    return fields;
  }
  if (part == TransformBoxPart::rotate) return {Field::rotation};
  if (part == TransformBoxPart::pivot) return {Field::pivot_x, Field::pivot_y, Field::position_x, Field::position_y};
  return {Field::position_x, Field::position_y};
}

std::optional<double> number(const core::GraphHandleValues& values, std::string_view field) {
  const auto value = values(field);
  if (!value) return std::nullopt;
  if (const auto* real = std::get_if<double>(&*value)) return *real;
  if (const auto* integer = std::get_if<std::int64_t>(&*value)) return static_cast<double>(*integer);
  return std::nullopt;
}

bool point_in_quad(const std::array<QPointF, 4>& quad, QPointF point) {
  bool inside = false;
  for (std::size_t i = 0, j = 3; i < 4; j = i++) {
    const auto& a = quad[i];
    const auto& b = quad[j];
    if ((a.y() > point.y()) != (b.y() > point.y()) &&
        point.x() < (b.x() - a.x()) * (point.y() - a.y()) / (b.y() - a.y()) + a.x())
      inside = !inside;
  }
  return inside;
}

}  // namespace

std::optional<ProductCanvas::TransformBoxLayout> ProductCanvas::transform_box_layout() const {
  const auto& preview = editor_.node_graphs.graph_viewport_preview();
  if (preview && !editor_.node_graphs.graph_viewport_field() && !graph_member_selected()) {
    auto node = graph_node_handle_layout();
    if (!node || !core::graph_transform_node(node->settings) || !node->context.input_bounds ||
        node->context.input_bounds->empty()) return std::nullopt;
    const auto values = graph_node_handle_values(*node);
    const auto origin = core::graph_transform_pivot_origin(node->settings, values, node->context);
    if (!origin) return std::nullopt;
    TransformBoxLayout layout;
    layout.box.bounds = *node->context.input_bounds;
    layout.box.pivot_origin = *origin;
    for (const auto& field : kBoxFields) {
      const auto value = number(values, field.node);
      if (!value) return std::nullopt;
      layout.box.values.*field.member = *value;
    }
    if (const auto uniform = values(core::kGraphTransformUniformScale))
      if (const auto* flag = std::get_if<bool>(&*uniform)) layout.box.values.uniform_scale = *flag;
    layout.owner_world = node->owner_world;
    layout.node = std::move(*node);
    return layout;
  }
  const auto effect = effect_handle_layout();
  if (!effect.transform_box) return std::nullopt;
  const auto& settings = effect.effect.transform;
  const auto& bounds = effect.source_bounds;
  TransformBoxLayout layout;
  layout.box.bounds = bounds;
  layout.box.pivot_origin = {bounds.x + bounds.width * .5, bounds.y + bounds.height * .5};
  layout.box.values = {settings.position_x, settings.position_y, settings.rotation, settings.scale_x,
                       settings.scale_y, settings.pivot_x, settings.pivot_y, settings.uniform_scale};
  layout.owner_world = effect.owner_to_world;
  layout.effect = effect.selection;
  return layout;
}

std::array<QPointF, 10> ProductCanvas::transform_box_view_points(const TransformBoxLayout& layout) const {
  const auto projection = current_projection();
  const auto view = [&](core::Point local) {
    const auto point = projection.world_to_view(core::transform_point(layout.owner_world, local));
    return QPointF(point.x, point.y);
  };
  const auto local = transform_box_quad(layout.box);
  const std::array<QPointF, 4> quad{view(local[0]), view(local[1]), view(local[2]), view(local[3])};
  const QPointF top = (quad[0] + quad[1]) * .5, right = (quad[1] + quad[2]) * .5;
  const QPointF bottom = (quad[2] + quad[3]) * .5, left = (quad[3] + quad[0]) * .5;
  const QPointF center = (quad[0] + quad[1] + quad[2] + quad[3]) * .25;
  // The rotate handle sits above the top side, as the renderer draws the Move tool's box.
  QPointF outward = top - center;
  const qreal length = std::hypot(outward.x(), outward.y());
  outward = length > 1.e-6 ? outward / length : QPointF{0., -1.};
  return {{quad[0], top, quad[1], right, quad[2], bottom, quad[3], left, top + outward * 24.,
           view(transform_box_pivot(layout.box))}};
}

std::optional<QPointF> ProductCanvas::transform_box_handle_view(std::size_t index) const {
  const auto layout = transform_box_layout();
  if (!layout || index >= 10) return std::nullopt;
  return transform_box_view_points(*layout)[index];
}

std::optional<TransformHandle> ProductCanvas::hit_transform_box(QPointF point) const {
  const auto layout = transform_box_layout();
  if (!layout) return std::nullopt;
  const auto points = transform_box_view_points(*layout);
  const auto handle = [](std::size_t index) {
    return static_cast<TransformHandle>(static_cast<std::size_t>(TransformHandle::transform_box_north_west) + index);
  };
  // The pivot first, then rotate and the resize handles, with the Move tool's hit sizes.
  for (std::size_t index = points.size(); index-- > 0;) {
    const qreal half = index == 8 ? 6.5 : 5.5;
    if (QRectF(points[index].x() - half, points[index].y() - half, half * 2., half * 2.).contains(point))
      return handle(index);
  }
  if (point_in_quad({points[0], points[2], points[4], points[6]}, point)) return TransformHandle::transform_box_move;
  return std::nullopt;
}

std::vector<core::AnimationPropertyAddress> ProductCanvas::transform_box_addresses(TransformHandle handle) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto layout = is_transform_box_handle(handle) ? transform_box_layout() : std::nullopt;
  if (!layout) return result;
  const auto part = static_cast<TransformBoxPart>(transform_box_part_index(handle));
  for (const auto index : part_fields(part, layout->box.values.uniform_scale)) {
    const auto& field = kBoxFields[index];
    if (layout->effect) {
      result.push_back({layout->effect->definition, core::effect_animation_property(layout->effect->effect, field.effect)});
      continue;
    }
    for (auto& address : graph_node_field_addresses(*layout->node, field.node)) result.push_back(std::move(address));
  }
  return result;
}

bool ProductCanvas::apply_transform_box_overlay(renderer::CanvasOverlay& overlay) const {
  const auto layout = transform_box_layout();
  if (!layout) return false;
  const auto quad = transform_box_quad(layout->box);
  for (std::size_t index = 0; index < quad.size(); ++index)
    overlay.world_quad[index] = core::transform_point(layout->owner_world, quad[index]);
  overlay.world_pivot = core::transform_point(layout->owner_world, transform_box_pivot(layout->box));
  overlay.show_handles = true;
  overlay.origin_circle = false;
  overlay.resize_handles_disabled = false;
  const bool hovered = hovered_handle_ && is_transform_box_handle(*hovered_handle_) &&
      *hovered_handle_ != TransformHandle::transform_box_move;
  overlay.hovered_handle = hovered ? static_cast<std::int16_t>(transform_box_part_index(*hovered_handle_)) : std::int16_t{-1};
  return true;
}

bool ProductCanvas::begin_transform_box_drag(TransformHandle handle, QPointF point) {
  if (!is_transform_box_handle(handle)) return false;
  auto layout = transform_box_layout();
  const auto inverse = layout ? core::inverse(layout->owner_world) : std::nullopt;
  if (!layout || !inverse) return true;
  const auto addresses = transform_box_addresses(handle);
  const bool editable = !addresses.empty() && std::ranges::all_of(addresses, [this](const auto& address) {
    return core::animation_component_editable(editor_.session.document(), address);
  });
  if (!editable) {
    status_changed_(layout->node ? QStringLiteral("This node setting is locked or driven by its graph")
                                 : QStringLiteral("This Transform setting is locked or driven"));
    return true;
  }
  if (!editor_.session.begin_transaction(layout->effect ? "Effect Canvas Widget Drag" : "Graph Node Handle Drag").ok)
    return true;
  active_handle_ = handle;
  gesture_updates_.begin_gesture();
  handle_start_view_ = point;
  handle_start_projection_ = current_projection();
  handle_start_world_inverse_ = *inverse;
  transform_box_start_pointer_ = core::transform_point(*inverse,
      handle_start_projection_.view_to_world({point.x(), point.y()}));
  const auto pivot = transform_box_pivot(layout->box);
  transform_box_angle_delta_ = 0;
  transform_box_pointer_angle_ = std::atan2(transform_box_start_pointer_.y - pivot.y,
                                            transform_box_start_pointer_.x - pivot.x);
  transform_box_drag_ = std::move(*layout);
  return true;
}

bool ProductCanvas::apply_transform_box_sample(QPointF point) {
  if (!active_handle_ || !is_transform_box_handle(*active_handle_)) return false;
  const auto current = transform_box_layout();
  if (!current || !transform_box_drag_) return true;
  const auto& start = transform_box_drag_->box;
  const auto part = static_cast<TransformBoxPart>(transform_box_part_index(*active_handle_));
  const auto pointer = core::transform_point(handle_start_world_inverse_,
                                             handle_start_projection_.view_to_world({point.x(), point.y()}));
  double rotation_delta = 0;
  if (part == TransformBoxPart::rotate) {
    // Continuous through +/-180 degrees, with the shared angle snapping (Ctrl, Shift).
    const auto pivot = transform_box_pivot(start);
    if (std::hypot(pointer.x - pivot.x, pointer.y - pivot.y) <= 1.e-9) return true;
    const double angle = std::atan2(pointer.y - pivot.y, pointer.x - pivot.x);
    transform_box_angle_delta_ += std::remainder(angle - transform_box_pointer_angle_, 2 * std::numbers::pi);
    transform_box_pointer_angle_ = angle;
    rotation_delta = core::snapped_rotation_delta_degrees(transform_box_angle_delta_ * 180 / std::numbers::pi,
        snap_preferences_, handle_modifiers_.testFlag(Qt::ControlModifier), handle_modifiers_.testFlag(Qt::ShiftModifier));
  }
  const auto next = transform_box_drag(start, part, transform_box_start_pointer_, pointer, rotation_delta,
                                       handle_modifiers_.testFlag(Qt::ShiftModifier));
  const auto& now = current->box.values;
  core::ActionResult result{true, {}};
  if (current->effect) {
    core::RasterTransformPatch patch;
    const auto set = [](std::optional<double>& field, double value, double was) {
      if (std::abs(value - was) > 1.e-9) field = value;
    };
    set(patch.position_x, next.position_x, now.position_x);
    set(patch.position_y, next.position_y, now.position_y);
    set(patch.rotation, next.rotation, now.rotation);
    set(patch.scale_x, next.scale_x, now.scale_x);
    if (!next.uniform_scale) set(patch.scale_y, next.scale_y, now.scale_y);
    set(patch.pivot_x, next.pivot_x, now.pivot_x);
    set(patch.pivot_y, next.pivot_y, now.pivot_y);
    if (patch == core::RasterTransformPatch{}) return true;
    core::EffectProperties properties;
    properties.transform = patch;
    result = editor_.effects.set_effect_properties({*current->effect}, properties, "Effect Canvas Widget Drag");
  } else {
    for (std::size_t index = 0; index < kBoxFields.size() && result.ok; ++index) {
      if (index == Field::scale_y && next.uniform_scale) continue;
      const auto& field = kBoxFields[index];
      if (std::abs(next.*field.member - now.*field.member) <= 1.e-9) continue;
      const auto addresses = graph_node_field_addresses(*current->node, field.node);
      if (!addresses.empty()) result = editor_.node_graphs.edit_graph_values(addresses, next.*field.member);
    }
  }
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return true;
  }
  submit_scene_and_overlays();
  return true;
}

core::ActionResult ProductCanvas::reset_transform_box_handle(TransformHandle handle) {
  const auto layout = is_transform_box_handle(handle) ? transform_box_layout() : std::nullopt;
  if (!layout) return {false, "The Transform handle is unavailable"};
  const auto part = static_cast<TransformBoxPart>(transform_box_part_index(handle));
  const auto next = transform_box_reset(layout->box, part);
  // Only what Reset changes: a resize Reset keeps Position, a Pivot Reset compensates it.
  std::vector<std::size_t> fields;
  for (const auto index : part_fields(part, next.uniform_scale))
    if (std::abs(next.*kBoxFields[index].member - layout->box.values.*kBoxFields[index].member) > 1.e-9)
      fields.push_back(index);
  if (fields.empty()) return {true, {}};
  auto result = editor_.session.begin_transaction("Reset Transform Handle");
  if (!result.ok) return result;
  if (layout->effect) {
    core::RasterTransformPatch patch;
    for (const auto index : fields) {
      const double value = next.*kBoxFields[index].member;
      switch (index) {
        case Field::position_x: patch.position_x = value; break;
        case Field::position_y: patch.position_y = value; break;
        case Field::rotation: patch.rotation = value; break;
        case Field::scale_x: patch.scale_x = value; break;
        case Field::scale_y: patch.scale_y = value; break;
        case Field::pivot_x: patch.pivot_x = value; break;
        default: patch.pivot_y = value; break;
      }
    }
    core::EffectProperties properties;
    properties.transform = patch;
    result = editor_.effects.set_effect_properties({*layout->effect}, properties, "Reset Transform Handle");
  } else {
    for (const auto index : fields) {
      if (!result.ok) break;
      const auto& field = kBoxFields[index];
      result = editor_.node_graphs.edit_graph_values(graph_node_field_addresses(*layout->node, field.node),
                                                      next.*field.member);
    }
  }
  if (result.ok) return editor_.session.commit_transaction();
  (void)editor_.session.cancel_transaction();
  return result;
}

}  // namespace vecto::ui::windows
