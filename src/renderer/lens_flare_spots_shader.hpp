#pragma once
#include "include/effects/SkRuntimeEffect.h"

namespace vecto::renderer::detail {
// The Bright Spots (LF-4b) detection passes, in order. Every pass after `pool` runs over
// one texel per analysis cell (cells x 1, in row order).
//   pool       analysis texel: (max luminance, mean luminance, luminance centroid in
//              the texel) or, in mode 1, the mean colour
//   cells      the cell's spot: (offset from the cell centre, score, weight) or, in
//              mode 1, (radius of a disc of its area, peak luminance, the cell's share)
//   spacing    the Min Spacing weight (first by every spot, then by the survivors)
//   rank       (rank by brightness, brightness)
//   final      the flare's state / colour, or the report (mode 2)
//   visibility each light's (V, centroid) over its disc at the found position
enum class LensFlareSpotPass { pool, cells, spacing, rank, final, visibility };
[[nodiscard]] const SkRuntimeEffect& lens_flare_spot_effect(LensFlareSpotPass);
} // namespace vecto::renderer::detail
