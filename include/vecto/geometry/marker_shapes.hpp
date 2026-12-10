#pragma once

#include "vecto/core/bezier_handles_intent.hpp"
#include "vecto/core/canonical_path.hpp"

#include <memory>

namespace vecto::geometry {

// Shared unit point-marker paths (Halftone marks, Bezier Handles markers), centred on the
// origin: a circle and a square of extent 1, and regular polygons inscribed in a circle of
// radius 0.5 with their first vertex pointing up (towards negative y). All contours run the
// same way, so markers merged into one path union under the non-zero rule.
[[nodiscard]] core::CanonicalPath unit_marker_path(core::MarkerShape shape);
// One immutable shared instance per shape.
[[nodiscard]] std::shared_ptr<const core::CanonicalPath> shared_unit_marker_path(core::MarkerShape shape);
// The larger side of the unit marker's bounding box (1 for circle, square and diamond).
[[nodiscard]] double unit_marker_extent(core::MarkerShape shape);

}  // namespace vecto::geometry
