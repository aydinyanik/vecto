#include "selection_resize.hpp"
#include "held_children.hpp"
#include "shape_resize_plan.hpp"
#include "solved_channel_edits.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/parametric_3d.hpp"
#include "vecto/core/transform_prefix_space.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
Point center(Rect r) { return {r.x + r.width * .5, r.y + r.height * .5}; }
}

ActionResult PropertyCommands::stream_target_properties(const std::vector<TargetPropertyEdits>& groups) {
  auto& transaction = editor_.session_.transaction;
  if (!transaction) return {false, "Selection resize requires an active transaction"};
  std::vector<PropertyEdit> edits;
  std::vector<std::vector<Uuid>> owners;
  std::vector<PathIntent> paths;
  for (const auto& group : groups) {
    if (std::ranges::find(transaction->captured_targets, group.owner) == transaction->captured_targets.end() ||
        !editor_.session_.document.contains_node(group.owner)) return {false, "Resize target is unavailable"};
    auto eligible = std::vector{group.owner};
    drop_solved_targets(editor_, eligible, {kTransformPositionX, kTransformPositionY,
                                         kTransformRotation, kTransformScaleX, kTransformScaleY});
    if (eligible.empty()) return {false, "Selection contains a solved transform"};
    if (group.path_shape) {
      if (group.path_shape->id != group.owner || !editor_.session_.document.find_path(group.owner))
        return {false, "Curve resize target is unavailable"};
      paths.push_back(*group.path_shape);
    }
    for (const auto& edit : group.edits) {
      const bool supported = edit.id == kTransformPositionX || edit.id == kTransformPositionY ||
          edit.id == kTransformRotation || edit.id == kTransformScaleX || edit.id == kTransformScaleY ||
          edit.id == kPrimitiveWidth || edit.id == kPrimitiveHeight || edit.id == kPrimitiveRadius ||
          edit.id == kPrimitiveInnerRadius || edit.id == kPrimitiveHoleRadius ||
          edit.id == kTextFrameWidth || edit.id == kTextFrameHeight ||
          edit.id == "primitive.barcode.module_size" || edit.id == "primitive.barcode.height" ||
          std::ranges::any_of(parametric_3d_numbers(), [&](const auto& number) { return number.id == edit.id; });
      const bool barcode_color = edit.id == "primitive.barcode.background" &&
          std::holds_alternative<Color>(edit.value);
      if (!barcode_color && (!supported || !std::holds_alternative<double>(edit.value)))
        return {false, "Selection manipulation requires native-size or transform numbers"};
      edits.push_back(edit);
      owners.push_back({group.owner});
    }
  }
  if (edits.empty()) return {true, {}};
  transaction->position_feedback_excluded = true;
  editor_.evaluation_.defer_playback_retention();
  const auto result = editor_.apply_edits(edits, transaction->captured_targets, &owners,
                                          paths.empty() ? nullptr : &paths);
  if (!result.ok) return result;
  if (const auto held = keep_held_children_in_place(editor_); !held.ok) return held;
  return result;
}

ActionResult SelectionResize::capture(const Document& document, const EvaluatedScene& scene,
                                      const std::vector<Uuid>& selected) {
  items_.clear();
  for (const auto& id : document.hierarchy_roots(selected)) {
    const auto* transform = document.transform_of(id);
    const auto parent = transform_input_world_matrix(document, id);
    const auto inv = parent ? inverse(*parent) : std::nullopt;
    if (!transform || !inv || document.effective_lock(id, LockScope::transform))
      return {false, "Selection contains a locked or unavailable transform"};
    // `parent` already includes the retained transform input; keep only the authored channels here.
    auto channels = *transform;
    channels.animation_space.reset();
    channels.prefixes.clear();
    const auto local_transform = decompose(affine_from(channels), transform->origin);
    if (!local_transform || local_transform->affine)
      return {false, "This selection contains existing shear; resize its unsheared source"};
    Item item{id, transform->affine ? *local_transform : channels, compose(*parent, affine_from(channels)), *parent, *inv, {}, {}, {}};
    const auto proxy = std::ranges::find(scene.manipulation_proxies, id, &ManipulationProxy::owner);
    if (proxy != scene.manipulation_proxies.end()) item.local = proxy->local_bounds;
    if (const auto* primitive = document.find_primitive(id)) {
      item.primitive = *primitive;
      if (proxy == scene.manipulation_proxies.end()) item.local = make_primitive_path(*primitive).bounds;
    }
    if (const auto* text = document.find_text(id); text && text->layout_mode == TextLayoutMode::area)
      item.text_frame = Point{text->frame_width, text->frame_height};
    if (const auto* path = document.find_path(id)) item.path = *path;
    item.transform_only = document.raster.find_image(id) || document.raster.find_paint_layer(id);
    const auto world_bounds = transformed_bounds(item.local, item.world);
    bounds_ = items_.empty() ? world_bounds : united(bounds_, world_bounds);
    items_.push_back(std::move(item));
  }
  if (items_.empty()) return {false, "Select objects to resize or rotate"};
  pivot_ = items_.size() == 1 ? transform_point(items_.front().world, items_.front().transform.origin)
                            : center(bounds_);
  return {true, {}};
}

ActionResult SelectionResize::sample(Point factors, Point anchor, bool shape, double degrees, bool rotating,
                                     std::vector<TargetPropertyEdits>& output) const {
  output.clear();
  if (!std::isfinite(factors.x) || !std::isfinite(factors.y) || factors.x <= 0 || factors.y <= 0 ||
      !std::isfinite(degrees)) return {false, "Invalid selection resize"};
  const double angle = degrees * std::numbers::pi / 180.;
  const double c = std::cos(angle), s = std::sin(angle);
  const AffineTransform change{c * factors.x, s * factors.x, -s * factors.y, c * factors.y,
      anchor.x - c * factors.x * anchor.x + s * factors.y * anchor.y,
      anchor.y - s * factors.x * anchor.x - c * factors.y * anchor.y};
  for (const auto& item : items_) {
    TargetPropertyEdits result{item.id, {}};
    auto next = item.transform;
    auto local = item.local;
    const bool native_shape = shape && !item.transform_only;
    if (rotating) {
      const auto rotated = decompose(compose(item.parent_inverse, compose(change, item.world)), next.origin);
      if (!rotated || rotated->affine) return {false, "Rotation under this parent would require shear"};
      next = *rotated;
      next.rotation += 360. * std::round((item.transform.rotation + degrees - next.rotation) / 360.);
    } else if (native_shape) {
      if ((!item.primitive && !item.text_frame && !item.path) || (item.primitive && artboard_frame_primitive(item.primitive->kind)))
        return {false, "Shared Shape resizing requires primitives, Curves or area text; use Transforms for this selection"};
      const auto inv_world = inverse(item.world);
      if (!inv_world) return {false, "The selected shape has a singular transform"};
      const auto local_change = compose(*inv_world, compose(change, item.world));
      Point native{local_change.a, local_change.d};
      const bool constrained = item.primitive && (radial_shape(item.primitive->kind) ||
          (item.primitive->kind == PrimitiveKind::grid && item.primitive->grid_spacing_linked));
      if (constrained || std::abs(local_change.b) > 1e-8 || std::abs(local_change.c) > 1e-8)
        native = {std::min(factors.x, factors.y), std::min(factors.x, factors.y)};
      if (item.primitive) {
        const auto plan = primitive_shape_resize(*item.primitive, native);
        result.edits = plan.edits; local = plan.bounds;
      } else if (item.path) {
        result.path_shape = *item.path;
        const auto pivot = center(item.local);
        for (auto& contour : result.path_shape->contours) for (auto& point : contour.anchors) {
          point.position = {pivot.x + (point.position.x - pivot.x) * native.x,
                            pivot.y + (point.position.y - pivot.y) * native.y};
          for (auto* handle : {&point.incoming, &point.outgoing}) if (*handle) {
            (*handle)->x *= native.x; (*handle)->y *= native.y;
          }
        }
        local = {pivot.x - item.local.width * native.x * .5,
                 pivot.y - item.local.height * native.y * .5,
                 item.local.width * native.x, item.local.height * native.y};
      } else {
        local.width = item.text_frame->x * native.x; local.height = item.text_frame->y * native.y;
        result.edits = {{std::string(kTextFrameWidth), local.width}, {std::string(kTextFrameHeight), local.height}};
      }
    } else {
      const auto inv_world = inverse(item.world);
      if (!inv_world) return {false, "The selected transform cannot be inverted"};
      const auto local_change = compose(*inv_world, compose(change, item.world));
      const double fit = std::min(factors.x, factors.y);
      const bool stretch = std::abs(local_change.b) < 1e-8 && std::abs(local_change.c) < 1e-8;
      next.scale = {next.scale.x * (stretch ? local_change.a : fit),
                    next.scale.y * (stretch ? local_change.d : fit)};
    }
    // Fit about the geometry center, independently of an offset authored pivot.
    const auto wanted = transform_point(change, transform_point(item.world, center(item.local)));
    const auto current = transform_point(compose(item.parent, affine_from(next)), center(local));
    const auto a = transform_point(item.parent_inverse, wanted);
    const auto b = transform_point(item.parent_inverse, current);
    next.position.x += a.x - b.x;
    next.position.y += a.y - b.y;
    const auto number = [&](std::string_view property, double value) {
      result.edits.push_back({std::string(property), value});
    };
    number(kTransformPositionX, next.position.x);
    number(kTransformPositionY, next.position.y);
    if (rotating) number(kTransformRotation, next.rotation);
    if (!native_shape) {
      number(kTransformScaleX, next.scale.x);
      number(kTransformScaleY, next.scale.y);
    }
    output.push_back(std::move(result));
  }
  return {true, {}};
}
} // namespace vecto::core
