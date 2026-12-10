#include "parallel_walk.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/point_population.hpp"
#include "cache_budgets.hpp"
#include "../geometry/point_selection_geometry.hpp"

#include <algorithm>

namespace vecto::core {
namespace {

ContentFingerprint editable_path_cache_key(const PathIntent &value) {
  ContentHasher stream;
  stream << value.id.text() << value.even_odd << value.contours.size();
  for (const auto &contour : value.contours) {
    stream << contour.id.text() << contour.closed << contour.anchors.size();
    for (const auto &anchor : contour.anchors) {
      stream << anchor.id.text() << anchor.position.x << anchor.position.y;
      if (anchor.incoming) stream << 'i' << anchor.incoming->x << anchor.incoming->y;
      if (anchor.outgoing) stream << 'o' << anchor.outgoing->x << anchor.outgoing->y;
      stream << anchor.type;
      if (anchor.corner_radius) stream << 'r' << *anchor.corner_radius;
      stream << '|';
    }
  }
  return stream.finish();
}

bool finite_rect(Rect value) noexcept {
  return is_finite(value.x) && is_finite(value.y) && is_finite(value.width) &&
         is_finite(value.height);
}

} // namespace

std::optional<DrawItem> RectangleEvaluator::make_path_item(
    const PathIntent &path, const BasePaint &paint, const ArtboardIntent &artboard, const Uuid &owner,
    AffineTransform world_matrix, EvaluationMetrics &update,
    std::optional<EvaluationWarning> &warning, ParallelWalkWrites* writes) {
  ++update.intent_items_examined;
  if (!path.enabled)
    return std::nullopt;
  const auto key = editable_path_cache_key(path);
  const auto* cached = find_path_entry(key, writes);
  if (!cached) {
    auto geometry =
        std::make_shared<const CanonicalPath>(make_editable_path(path));
    const auto bytes = canonical_path_bytes(*geometry);
    cached = &store_path_entry(key, path.id.text(), owner_group(path.id.text()), bytes,
        CacheEntry{0.0, 0.0, 0.0, std::move(geometry)}, kCacheEntriesPerOwner, writes);
    ++update.source_path_evaluations;
    ++update.path_misses;
    ++update.geometry_version;
  } else {
    ++update.path_hits;
  }
  auto source = cached->path;
  const auto selections = authored_point_selections(*source, path);
  if (source->selections != selections) {
    auto rebound = std::make_shared<CanonicalPath>(*source);
    rebound->selections = selections;
    if (writes) writes->log.emplace_back(ParallelWalkWrites::PathRebind{key, source, rebound});
    else if (auto* entry = paths_.find(key)) entry->path = rebound;
    source = std::move(rebound);
  }
  const auto deformed=physics_deformed_paths_.find(path.id.text());
  const auto geometry=deformed==physics_deformed_paths_.end()?source:deformed->second;
  if (!geometry || geometry->elements.empty())
    return std::nullopt;
  const bool has_drawable_segment = std::ranges::any_of(
      geometry->elements, [](const PathElement &element) {
        return element.verb == PathVerb::line ||
               element.verb == PathVerb::quadratic ||
               element.verb == PathVerb::cubic;
      });
  if (!has_drawable_segment)
    return std::nullopt;

  // A path with a stroke in its appearance is a stroke item; its width pads the bounds.
  const bool stroked = paint.stroke.has_value();
  DrawItem item{owner,
                geometry,
                {},
                decompose(world_matrix).value_or(TransformIntent{}),
                stroked ? paint.stroke->color : paint.fill.color,
                artboard.id};
  if (owner != path.id)
    item.source = path.id;
  item.world_matrix = world_matrix;
  item.role = stroked ? DrawRole::stroke : DrawRole::fill;
  if (stroked)
    item.stroke = *paint.stroke;
  item.local_bounds = item.path->bounds;
  if (stroked) {
    // Zero-width Knife cutters still carry an intersectable centerline. Keep a
    // nonempty spatial bound without changing authored width or cut geometry.
    const double half = std::max(paint.stroke->width * 0.5, 1e-6);
    // Open horizontal/vertical and total-zero paths still have a visible Stroke
    // footprint; Rect::empty() must not erase that authored stroke geometry.
    item.local_bounds = {item.local_bounds.x - half, item.local_bounds.y - half,
                         item.local_bounds.width + half * 2.0,
                         item.local_bounds.height + half * 2.0};
  }
  item.transformed_bounds =
      transformed_bounds(item.local_bounds, item.world_matrix);
  item.visual_bounds = padded(item.transformed_bounds, 1.0);
  if (!finite_rect(item.transformed_bounds) ||
      !finite_rect(item.visual_bounds)) {
    warning = EvaluationWarning{
        path.id, "derived editable path geometry is non-finite or overflowed",
        true};
    return std::nullopt;
  }
  // A finite zero-scale transform is a valid empty result, not stale geometry.
  if (item.transformed_bounds.empty())
    return std::nullopt;
  return item;
}

} // namespace vecto::core
