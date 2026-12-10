#pragma once

#include "vecto/core/canonical_path.hpp"
#include "vecto/core/curve_interpolation.hpp"

#include <cstddef>
#include <functional>

namespace vecto::geometry {

// A per-anchor parameter value, read at the anchor and the path element that
// ends there (the move for a contour's first anchor). Empty uses the authored value.
using CurveAnchorValue = std::function<double(core::Point anchor, std::size_t element)>;

struct CurveInterpolationFields final {
  CurveAnchorValue tension;   // percent, Smooth only
  CurveAnchorValue strength;  // percent
};

// Rebuilds every contour of `path` through its anchors with `settings.mode`
// (core::CurveInterpolation). Each source element keeps its place: a segment
// becomes one cubic (or line), Step splits it at its corner, and a closed
// contour's implicit closing edge becomes an explicit segment. Selection,
// anchor and contour ranges follow the rebuilt elements. Keep, contours with
// one anchor, and closed contours with fewer than three anchors pass through.
[[nodiscard]] core::CanonicalPath interpolate_curve(
    const core::CanonicalPath& path, const core::CurveInterpolationIntent& settings,
    const CurveInterpolationFields& fields = {});

// The most elements interpolate_curve can produce for `path` (Step doubles segments).
[[nodiscard]] std::size_t interpolated_element_bound(
    const core::CanonicalPath& path, core::CurveInterpolation mode) noexcept;

}  // namespace vecto::geometry
