#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/alignment_commands.hpp"
#include "vecto/core/transform_prefix_space.hpp"
#include "object_intent_edit.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {

ActionResult alignment_failure(std::string message) {
  return {false, std::move(message)};
}

std::vector<Uuid> visual_roots(const Document& document, std::vector<Uuid> selection) {
  std::erase_if(selection, [&](const auto& id) {
    const auto* image = document.raster.find_image(id);
    return image && is_editorial_audio(*image);
  });
  return document.hierarchy_roots(selection);
}

std::optional<Rect> exact_world_bounds(const Document& document,
                                       const EvaluatedScene& scene,
                                       const Uuid& owner,
                                       bool include_empty_parents = true) {
  std::optional<Rect> result;
  const auto include = [&](Rect bounds) {
    if (bounds.empty()) return;
    result = result ? united(*result, bounds) : std::optional<Rect>{bounds};
  };
  for (const auto& proxy : scene.manipulation_proxies) {
    if (proxy.owner != owner || (!include_empty_parents && proxy.empty_parent)) continue;
    const auto authored_world = document.world_matrix(owner);
    include(transformed_bounds(proxy.local_bounds,
                               authored_world.value_or(proxy.world_matrix)));
  }
  if (result) return result;
  for (const auto& item : scene.items) {
    if (item.owner == owner) include(item.transformed_bounds);
  }
  return result;
}

std::optional<Rect> alignment_world_bounds(const Document& document,
                                         const EvaluatedScene& scene,
                                         const Uuid& owner) {
  // Fields and forces have controls rather than geometry. Other empty objects
  // also align by pivot, without counting their synthetic manipulation boxes.
  if (!document.find_field(owner) && !document.physics.find_physics_force(owner)) {
    if (const auto bounds = exact_world_bounds(document, scene, owner, false)) return bounds;
  }
  const auto* transform = document.transform_of(owner);
  const auto world = document.world_matrix(owner);
  if (!transform || !world) return std::nullopt;
  const auto pivot = transform_point(*world, transform->origin);
  return Rect{pivot.x, pivot.y, 0.0, 0.0};
}

Point transformed_vector(AffineTransform matrix, Point vector) {
  const auto origin = transform_point(matrix, {});
  const auto endpoint = transform_point(matrix, vector);
  return {endpoint.x - origin.x, endpoint.y - origin.y};
}

void translate_transform(TransformIntent& transform, Point delta) {
  transform.position.x += delta.x;
  transform.position.y += delta.y;
  if (transform.affine) {
    (*transform.affine)[4] += delta.x;
    (*transform.affine)[5] += delta.y;
  }
}

}  // namespace

ActionResult AlignmentCommands::stream_alignment(AlignmentEdge edge, AlignmentReference reference) {
  if (!editor_.session_.transaction) return alignment_failure("alignment preview requires an active transaction");
  const auto before = editor_.session_.transaction->before;
  const auto captured = editor_.session_.transaction->captured_targets;
  editor_.restore(before);
  const auto roots = visual_roots(editor_.session_.document, captured);
  if (roots.empty() || (reference == AlignmentReference::selection && roots.size() < 2))
    return alignment_failure("alignment requires eligible selected objects");

  std::vector<Rect> bounds;
  bounds.reserve(roots.size());
  for (const auto& root : roots) {
    if (editor_.session_.document.effective_lock(root, LockScope::transform))
      return alignment_failure("a selected transform is locked");
    const auto value = alignment_world_bounds(editor_.session.evaluated_document(), editor_.evaluation_.evaluator().scene(), root);
    if (!value) return alignment_failure("selected object has no alignable bounds");
    bounds.push_back(*value);
  }

  Rect reference_bounds = bounds.front();
  if (reference == AlignmentReference::selection) {
    // Pivots are zero-area bounds; the geometry union would discard them.
    for (std::size_t index = 1; index < bounds.size(); ++index) {
      const auto& value = bounds[index];
      const double left = std::min(reference_bounds.x, value.x);
      const double top = std::min(reference_bounds.y, value.y);
      const double right = std::max(reference_bounds.x + reference_bounds.width,
                                    value.x + value.width);
      const double bottom = std::max(reference_bounds.y + reference_bounds.height,
                                     value.y + value.height);
      reference_bounds = {left, top, right - left, bottom - top};
    }
  } else {
    const auto found = std::ranges::find(editor_.evaluation_.evaluator().scene().artboards,
                                         editor_.session_.active_artboard_id, &EvaluatedArtboard::id);
    if (found == editor_.evaluation_.evaluator().scene().artboards.end())
      return alignment_failure("active artboard has no evaluated bounds");
    reference_bounds = found->world_bounds;
  }

  std::vector<Point> deltas(roots.size());
  for (std::size_t index = 0; index < roots.size(); ++index) {
    const auto& value = bounds[index];
    switch (edge) {
      case AlignmentEdge::left:
        deltas[index].x = reference_bounds.x - value.x; break;
      case AlignmentEdge::horizontal_center:
        deltas[index].x = reference_bounds.x + reference_bounds.width * 0.5 -
            (value.x + value.width * 0.5); break;
      case AlignmentEdge::right:
        deltas[index].x = reference_bounds.x + reference_bounds.width -
            (value.x + value.width); break;
      case AlignmentEdge::top:
        deltas[index].y = reference_bounds.y - value.y; break;
      case AlignmentEdge::vertical_center:
        deltas[index].y = reference_bounds.y + reference_bounds.height * 0.5 -
            (value.y + value.height * 0.5); break;
      case AlignmentEdge::bottom:
        deltas[index].y = reference_bounds.y + reference_bounds.height -
            (value.y + value.height); break;
    }
  }

  return apply_alignment_deltas(roots, deltas);
}

ActionResult AlignmentCommands::stream_distribution(DistributionKind kind) {
  if (!editor_.session_.transaction) return alignment_failure("distribution preview requires an active transaction");
  const auto before = editor_.session_.transaction->before;
  const auto captured = editor_.session_.transaction->captured_targets;
  editor_.restore(before);
  const auto roots = visual_roots(editor_.session_.document, captured);
  if (roots.size() < 3)
    return alignment_failure("distribution requires at least three selected objects");

  std::vector<Rect> bounds;
  bounds.reserve(roots.size());
  for (const auto& root : roots) {
    if (editor_.session_.document.effective_lock(root, LockScope::transform))
      return alignment_failure("a selected transform is locked");
    const auto value = alignment_world_bounds(editor_.session.evaluated_document(), editor_.evaluation_.evaluator().scene(), root);
    if (!value) return alignment_failure("selected object has no distributable bounds");
    bounds.push_back(*value);
  }

  const bool horizontal = kind == DistributionKind::horizontal_centers ||
      kind == DistributionKind::horizontal_gaps;
  const bool gaps = kind == DistributionKind::horizontal_gaps ||
      kind == DistributionKind::vertical_gaps;
  std::vector<std::size_t> order(roots.size());
  std::iota(order.begin(), order.end(), 0);
  const auto minimum = [&](std::size_t index) {
    return horizontal ? bounds[index].x : bounds[index].y;
  };
  const auto extent = [&](std::size_t index) {
    return horizontal ? bounds[index].width : bounds[index].height;
  };
  const auto center = [&](std::size_t index) {
    return minimum(index) + extent(index) * 0.5;
  };
  std::stable_sort(order.begin(), order.end(), [&](std::size_t left, std::size_t right) {
    return gaps ? minimum(left) < minimum(right) : center(left) < center(right);
  });

  std::vector<Point> deltas(roots.size());
  if (gaps) {
    const double span = minimum(order.back()) + extent(order.back()) - minimum(order.front());
    double occupied{};
    for (const auto index : order) occupied += extent(index);
    const double gap = (span - occupied) / static_cast<double>(order.size() - 1);
    double cursor = minimum(order.front()) + extent(order.front()) + gap;
    for (std::size_t ordinal = 1; ordinal + 1 < order.size(); ++ordinal) {
      const auto index = order[ordinal];
      const double delta = cursor - minimum(index);
      if (horizontal) deltas[index].x = delta; else deltas[index].y = delta;
      cursor += extent(index) + gap;
    }
  } else {
    const double first = center(order.front());
    const double step = (center(order.back()) - first) /
        static_cast<double>(order.size() - 1);
    for (std::size_t ordinal = 1; ordinal + 1 < order.size(); ++ordinal) {
      const auto index = order[ordinal];
      const double delta = first + step * static_cast<double>(ordinal) - center(index);
      if (horizontal) deltas[index].x = delta; else deltas[index].y = delta;
    }
  }

  return apply_alignment_deltas(roots, deltas);
}

ActionResult AlignmentCommands::stream_selection_transform(SelectionTransformOperation operation) {
  if (!editor_.session_.transaction)
    return alignment_failure("selection transform preview requires an active transaction");
  const auto before = editor_.session_.transaction->before;
  const auto captured = editor_.session_.transaction->captured_targets;
  editor_.restore(before);
  const auto roots = visual_roots(editor_.session_.document, captured);
  if (roots.empty())
    return alignment_failure("selection transform requires eligible selected objects");

  std::optional<Rect> selection_bounds;
  for (const auto& root : roots) {
    if (editor_.session_.document.effective_lock(root, LockScope::transform))
      return alignment_failure("a selected transform is locked");
    const auto bounds = exact_world_bounds(editor_.session.evaluated_document(), editor_.evaluation_.evaluator().scene(), root);
    if (!bounds)
      return alignment_failure("selected object has no transformable bounds");
    selection_bounds = selection_bounds ? united(*selection_bounds, *bounds) : bounds;
  }

  const Point center{
      selection_bounds->x + selection_bounds->width * 0.5,
      selection_bounds->y + selection_bounds->height * 0.5};
  AffineTransform world_operation;
  switch (operation) {
    case SelectionTransformOperation::mirror_horizontal:
      world_operation = {-1.0, 0.0, 0.0, 1.0, center.x * 2.0, 0.0};
      break;
    case SelectionTransformOperation::mirror_vertical:
      world_operation = {1.0, 0.0, 0.0, -1.0, 0.0, center.y * 2.0};
      break;
    case SelectionTransformOperation::rotate_clockwise_90:
      world_operation = {0.0, 1.0, -1.0, 0.0,
                         center.x + center.y, center.y - center.x};
      break;
    case SelectionTransformOperation::rotate_counterclockwise_90:
      world_operation = {0.0, -1.0, 1.0, 0.0,
                         center.x - center.y, center.y + center.x};
      break;
  }

  std::vector<AffineTransform> transformed;
  transformed.reserve(roots.size());
  for (const auto& root : roots) {
    const auto world = editor_.session.evaluated_document().world_matrix(root);
    if (!world)
      return alignment_failure("selected object has no world transform");
    transformed.push_back(compose(world_operation, *world));
  }
  const auto result = editor_.apply_world_transforms(roots, transformed);
  // Absolute previews restore the press snapshot, so revision comparisons alone
  // cannot classify a later move in this gesture as position-only.
  if (result.ok) editor_.session_.transaction->position_feedback_excluded = true;
  return result;
}

ActionResult AlignmentCommands::apply_alignment_deltas(const std::vector<Uuid>& roots,
                                                        const std::vector<Point>& world_deltas) {
  if (roots.size() != world_deltas.size())
    return alignment_failure("alignment delta count is invalid");
  Document candidate = editor_.session_.document;
  ObjectIntentBatch batch;

  const auto local_delta = [&](const Uuid& root, Point world_delta) -> std::optional<Point> {
    const auto parent_world = transform_input_world_matrix(editor_.session.evaluated_document(), root);
    const auto inverse_parent = parent_world ? inverse(*parent_world) : std::nullopt;
    return inverse_parent ? std::optional{transformed_vector(*inverse_parent, world_delta)}
                          : std::nullopt;
  };

  bool changed = false;
  for (std::size_t index = 0; index < roots.size(); ++index) {
    if (std::abs(world_deltas[index].x) <= 1.0e-12 &&
        std::abs(world_deltas[index].y) <= 1.0e-12) continue;
    const auto delta = local_delta(roots[index], world_deltas[index]);
    if (!delta) return alignment_failure("selected parent transform cannot be inverted");
    if (!batch.add_object(editor_.session_.document, roots[index], [&](TransformIntent& transform) {
          translate_transform(transform, *delta);
        }))
      return alignment_failure("selected object cannot be aligned");
    changed = true;
  }

  if (!changed) return {true, {}};
  if (!std::move(batch).commit(candidate))
    return alignment_failure("alignment was rejected without mutation");
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  return {true, {}};
}

ActionResult EditorCore::apply_world_transforms(
    const std::vector<Uuid>& roots,
    const std::vector<AffineTransform>& world_transforms) {
  if (roots.size() != world_transforms.size())
    return alignment_failure("selection transform count is invalid");

  Document candidate = session_.document;
  ObjectIntentBatch batch;

  for (std::size_t index = 0; index < roots.size(); ++index) {
    const auto* old = session_.document.transform_of(roots[index]);
    if (!old)
      return alignment_failure("selected object cannot be transformed");
    const auto parent_world = transform_input_world_matrix(session.evaluated_document(), roots[index]);
    const auto parent_inverse = parent_world ? inverse(*parent_world) : std::nullopt;
    if (!parent_inverse)
      return alignment_failure("selected parent transform cannot be inverted");
    const auto local_matrix = compose(*parent_inverse, world_transforms[index]);
    auto local = decompose(local_matrix, old->origin);
    if (!local)
      return alignment_failure("selection transform is not representable");
    local->animation_space = old->animation_space;
    local->prefixes = old->prefixes;

    if (!batch.add_object(session_.document, roots[index],
            [&](TransformIntent& transform) { transform = *local; }))
      return alignment_failure("selected object cannot be transformed");
  }

  if (!std::move(batch).commit(candidate))
    return alignment_failure("selection transform was rejected without mutation");
  session_.document = std::move(candidate);
  evaluate();
  return {true, {}};
}

}  // namespace vecto::core
