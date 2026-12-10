#pragma once
#include "vecto/core/evaluator.hpp"

#include <functional>
#include <optional>

namespace vecto::core {
// Warps an image or Paint Layer cel through a deformer. `rest_bounds` is the
// item's local rectangle before deformation, `source_to_deformer` maps that local
// space into the deformer's space and `map` deforms points there; the item's
// local space afterwards is the deformer's. Builds (or transports) the item's
// raster warp and grows its local bounds to the warp. Returns false, leaving the
// item without a warp, when the map fails; items without pixels are untouched.
// `parallel` builds cells concurrently and requires a thread-safe map. A `depth` (in
// the deformer's space) draws the warp's triangles from the lowest depth up, so folds
// of a Mesh Rig Binding stack by it. `loose` (deformer space) marks rectangles of nearly
// transparent pixels, warped with a looser tolerance.
bool warp_raster_item(DrawItem& item, Rect rest_bounds, AffineTransform source_to_deformer,
                      const std::function<std::optional<Point>(Point)>& map, EvaluationQuality quality,
                      AffineTransform deformer_to_view, bool parallel,
                      const std::function<double(Point)>& depth = {}, const std::function<bool(Rect)>& loose = {});
}  // namespace vecto::core
