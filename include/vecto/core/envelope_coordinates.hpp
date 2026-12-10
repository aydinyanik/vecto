#pragma once
// Envelope Coordinate Mode (TRACK-002; docs/features/motion-tracking.md 8.2, 8.3).
//
// The Envelope's eight corner values are one coordinate set read under one Step-sampled mode:
// - Normalized · Cage (the original semantics): corner positions as fractions of the modifier-local
//   cage (0, 0)-(Cage W, Cage H); the default unit corners leave the content unchanged.
// - Destinations · Owner Local: absolute corner positions in the modifier's local space (the
//   cage's own coordinates), so a corner stays where it is put when the cage or the upstream
//   geometry changes; this is what tracked corners and Pin to Surface write.
// Destinations are normalized by the cage when it exists and then take the same quadrilateral
// map. Interpolation chooses that map (Step-sampled, either mode): Bilinear (the default, the
// original deformation) or Perspective, the homography taking the cage rectangle onto the four
// corners, so straight lines stay straight and a plane seen in perspective is mapped exactly (Follow
// Surface uses it; the path evaluator subdivides cubics adaptively, envelope_path_projection.hpp). A
// Perspective Envelope whose corners do not define a homography (three collinear) or whose cage is
// degenerate falls back to the bilinear map. A degenerate cage (Cage W or H below
// kEnvelopeCageEpsilon, or not finite) cannot normalize: in Destinations mode that axis's cage
// parameter is fixed at 0.5, so the content lands midway between its destination edges (a flat
// cage maps to the midline of the quad) instead of exploding through a division by ~0. Normalized
// mode keeps its own behaviour (an exactly zero cage passes the content through).
#include "vecto/core/document_intents.hpp"
#include "vecto/core/projective_transform.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace vecto::core {
inline constexpr double kEnvelopeCageEpsilon = 1e-6;

[[nodiscard]] std::string_view envelope_coordinate_mode_name(EnvelopeCoordinateMode) noexcept;
[[nodiscard]] std::optional<EnvelopeCoordinateMode> parse_envelope_coordinate_mode(std::string_view) noexcept;
[[nodiscard]] std::string_view envelope_interpolation_name(EnvelopeInterpolation) noexcept;
[[nodiscard]] std::optional<EnvelopeInterpolation> parse_envelope_interpolation(std::string_view) noexcept;
[[nodiscard]] bool envelope_cage_degenerate(double width, double height) noexcept;
// The corners in modifier-local coordinates (where the canvas draws their handles), either mode.
[[nodiscard]] std::array<Point, 4> envelope_local_corners(const BendIntent&) noexcept;
// The corners normalized to the cage (the bilinear map's control points); none in Destinations
// mode over a degenerate cage.
[[nodiscard]] std::optional<std::array<Point, 4>> envelope_normalized_corners(const BendIntent&) noexcept;
// The stored value that puts a corner at modifier-local `local` under `mode`; none when Normalized
// needs a degenerate cage.
[[nodiscard]] std::optional<Point> envelope_stored_corner(EnvelopeCoordinateMode, double width, double height,
                                                          Point local) noexcept;
// The rest value of `corner` (TL, TR, BR, BL): the unit corner, or the cage corner in Destinations.
[[nodiscard]] Point envelope_rest_corner(EnvelopeCoordinateMode, double width, double height, std::size_t corner) noexcept;
// Whether the Envelope leaves its content unchanged (every corner at rest under its mode).
[[nodiscard]] bool envelope_identity(const BendIntent&) noexcept;
// The Perspective map: the homography taking `cage` onto the corners (in `cage`'s coordinates); none
// for Bilinear, a degenerate cage or corners without a homography.
[[nodiscard]] std::optional<ProjectiveTransform> envelope_homography(const BendIntent&, Rect cage) noexcept;
// The map of a point of the cage rectangle `cage` (the hierarchy uses (0, 0)-(Cage W, Cage H);
// Destinations are positions in the same coordinates as `cage`): bilinear, or the Perspective
// homography (a point beyond its horizon takes the bilinear value, so the result stays finite).
[[nodiscard]] Point envelope_map_point(const BendIntent&, Rect cage, Point point) noexcept;
}  // namespace vecto::core
