#pragma once
#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSurface.h"

namespace vecto::renderer { struct SceneDrawMetrics; }
namespace vecto::renderer::detail {
// Nearest-edge seeds of an alpha mask from a bounded GPU jump flood. Each texel
// stores the subpixel boundary position in `scale`-reduced mask pixels;
// alpha zero marks texels without a seed. Callers needing full-resolution contour
// interpolation may supply an explicit scratch pixel budget. A positive
// `max_distance` (in mask pixels) bounds the flood to seeds within that range,
// skipping the long jumps; texels farther from every edge stay empty.
// `refine_contour` localizes unfiltered seeds on the half-coverage contour as
// the filtered path always does, without reserving the filtered relief pyramid.
struct BevelDistanceImage final {
  sk_sp<SkImage> image;
  float scale{1};
  sk_sp<SkSurface> scratch;
  sk_sp<SkSurface> surface; // Retained for consumers that refine the same two planes.
};
[[nodiscard]] BevelDistanceImage bevel_distance_image(SkSurface& target, const sk_sp<SkImage>& mask,
    bool filtered, SceneDrawMetrics& metrics, double pixel_budget = 1024.0 * 1024.0, double max_distance = 0.0,
    bool refine_contour = false);
} // namespace vecto::renderer::detail
