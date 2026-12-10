#pragma once
// Perspective Envelope paths (TRACK-002 Follow Surface; docs/features/motion-tracking.md 9,
// envelope_coordinates.hpp): the exact image of a path under a homography, at evaluation time.
//
// A homography maps lines to lines, so a line segment is exact through its mapped end points. The
// image of a cubic is a rational curve, which no cubic matches exactly: each cubic (a quadratic is
// raised to one) becomes the Hermite cubic through its mapped end points with the mapped end
// derivatives (the homography's Jacobian applied to the handles), and is split at its parameter
// midpoint until that cubic lies within `tolerance` of the exact image at seven interior parameters
// (1/8 .. 7/8; a parametric bound, so the geometric distance is no larger there). Neighbouring
// pieces share their end points and end derivatives, so the result is C1 along a source cubic and
// keeps a smooth anchor smooth. Error falls with the fourth power of the piece length: a 4-cubic
// circle of radius 450 px under a 0.5 foreshortening needs about 30 pieces for 0.02 px. The
// evaluated path may therefore hold more segments than the authored one; authored intent is never
// changed. Any point on or beyond the homography's horizon fails the whole path.
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/projective_transform.hpp"

#include <cstddef>
#include <optional>

namespace vecto::core {
// Pieces one source cubic may split into (an emergency bound; realistic paths need tens).
inline constexpr std::size_t kEnvelopeProjectionMaxDepth = 18;

// `source` mapped through `homography` within `tolerance` (the output's units); `segments` counts
// the emitted drawing segments. None when a point lies beyond the horizon or the segment budget
// (1 << 20) is exceeded. Metadata (selections, anchor sources) is not carried over.
[[nodiscard]] std::optional<CanonicalPath> project_envelope_path(const CanonicalPath& source, const ProjectiveTransform& homography,
                                                                 double tolerance, std::size_t* segments = nullptr);
}  // namespace vecto::core
