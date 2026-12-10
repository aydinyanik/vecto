#pragma once
#include "vecto/core/canonical_path.hpp"

namespace vecto::geometry {
// Refits closed polygon contours (move, line... close) as cubics within
// `tolerance`, so traced outlines stay light to edit. A contour the fitter
// rejects keeps its polygon. Bounds come from the control points.
[[nodiscard]] core::CanonicalPath fit_closed_contours(const core::CanonicalPath& polygons, double tolerance);
}  // namespace vecto::geometry
