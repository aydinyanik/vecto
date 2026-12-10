#include "vecto/core/envelope_coordinates.hpp"

#include "vecto/core/tracking_surface.hpp"

#include <cmath>

namespace vecto::core {
namespace {
constexpr std::array<Point, 4> kUnitCorners{{{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}}};
bool degenerate(double extent) noexcept { return !std::isfinite(extent) || std::abs(extent) < kEnvelopeCageEpsilon; }
Point lerp(Point a, Point b, double t) noexcept { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }
Point bilinear(const std::array<Point, 4>& corners, double u, double v) noexcept {
  return lerp(lerp(corners[0], corners[1], u), lerp(corners[3], corners[2], u), v);
}
}  // namespace

std::string_view envelope_coordinate_mode_name(EnvelopeCoordinateMode mode) noexcept {
  return mode == EnvelopeCoordinateMode::destinations ? "destinations" : "normalized";
}

std::optional<EnvelopeCoordinateMode> parse_envelope_coordinate_mode(std::string_view value) noexcept {
  if (value == "normalized") return EnvelopeCoordinateMode::normalized;
  if (value == "destinations") return EnvelopeCoordinateMode::destinations;
  return std::nullopt;
}

std::string_view envelope_interpolation_name(EnvelopeInterpolation value) noexcept {
  return value == EnvelopeInterpolation::perspective ? "perspective" : "bilinear";
}

std::optional<EnvelopeInterpolation> parse_envelope_interpolation(std::string_view value) noexcept {
  if (value == "bilinear") return EnvelopeInterpolation::bilinear;
  if (value == "perspective") return EnvelopeInterpolation::perspective;
  return std::nullopt;
}

bool envelope_cage_degenerate(double width, double height) noexcept { return degenerate(width) || degenerate(height); }

std::array<Point, 4> envelope_local_corners(const BendIntent& envelope) noexcept {
  if (envelope.envelope_coordinate_mode == EnvelopeCoordinateMode::destinations) return envelope.envelope_corners;
  std::array<Point, 4> local{};
  for (std::size_t i = 0; i < 4; ++i)
    local[i] = {envelope.envelope_corners[i].x * envelope.width, envelope.envelope_corners[i].y * envelope.height};
  return local;
}

std::optional<std::array<Point, 4>> envelope_normalized_corners(const BendIntent& envelope) noexcept {
  if (envelope.envelope_coordinate_mode == EnvelopeCoordinateMode::normalized) return envelope.envelope_corners;
  if (envelope_cage_degenerate(envelope.width, envelope.height)) return std::nullopt;
  std::array<Point, 4> normalized{};
  for (std::size_t i = 0; i < 4; ++i)
    normalized[i] = {envelope.envelope_corners[i].x / envelope.width, envelope.envelope_corners[i].y / envelope.height};
  return normalized;
}

std::optional<Point> envelope_stored_corner(EnvelopeCoordinateMode mode, double width, double height, Point local) noexcept {
  if (mode == EnvelopeCoordinateMode::destinations) return local;
  if (envelope_cage_degenerate(width, height)) return std::nullopt;
  return Point{local.x / width, local.y / height};
}

Point envelope_rest_corner(EnvelopeCoordinateMode mode, double width, double height, std::size_t corner) noexcept {
  const auto unit = kUnitCorners[corner % 4];
  return mode == EnvelopeCoordinateMode::destinations ? Point{unit.x * width, unit.y * height} : unit;
}

bool envelope_identity(const BendIntent& envelope) noexcept {
  for (std::size_t i = 0; i < 4; ++i)
    if (envelope.envelope_corners[i] !=
        envelope_rest_corner(envelope.envelope_coordinate_mode, envelope.width, envelope.height, i))
      return false;
  return true;
}

std::optional<ProjectiveTransform> envelope_homography(const BendIntent& envelope, Rect cage) noexcept {
  if (envelope.envelope_interpolation != EnvelopeInterpolation::perspective || degenerate(cage.width) || degenerate(cage.height))
    return std::nullopt;
  std::array<Point, 4> quad = envelope.envelope_corners;
  if (envelope.envelope_coordinate_mode == EnvelopeCoordinateMode::normalized)
    for (auto& corner : quad) corner = {cage.x + corner.x * cage.width, cage.y + corner.y * cage.height};
  const auto unit_to_quad = surface_homography(quad);
  if (!unit_to_quad) return std::nullopt;
  // cage -> unit square, then the unit square onto the corners.
  const ProjectiveTransform to_unit{{1 / cage.width, 0, -cage.x / cage.width, 0, 1 / cage.height, -cage.y / cage.height, 0, 0, 1}};
  return compose(*unit_to_quad, to_unit);
}

Point envelope_map_point(const BendIntent& envelope, Rect cage, Point point) noexcept {
  if (const auto homography = envelope_homography(envelope, cage))
    if (const auto mapped = homography->in_front(point) ? homography->map(point) : std::nullopt) return *mapped;
  if (envelope.envelope_coordinate_mode == EnvelopeCoordinateMode::normalized) {
    // The original semantics, unchanged: an exactly zero cage passes the content through.
    if (cage.width == 0.0 || cage.height == 0.0) return point;
    const Point mapped = bilinear(envelope.envelope_corners, (point.x - cage.x) / cage.width, (point.y - cage.y) / cage.height);
    return {cage.x + mapped.x * cage.width, cage.y + mapped.y * cage.height};
  }
  // Destinations: normalized by the cage where it has an extent; a degenerate axis takes the
  // midway parameter (0.5) for every point.
  const bool flat_u = degenerate(cage.width), flat_v = degenerate(cage.height);
  const double u = flat_u ? 0.5 : (point.x - cage.x) / cage.width;
  const double v = flat_v ? 0.5 : (point.y - cage.y) / cage.height;
  if (flat_u || flat_v) return bilinear(envelope.envelope_corners, u, v);
  std::array<Point, 4> normalized{};
  for (std::size_t i = 0; i < 4; ++i)
    normalized[i] = {(envelope.envelope_corners[i].x - cage.x) / cage.width, (envelope.envelope_corners[i].y - cage.y) / cage.height};
  const Point mapped = bilinear(normalized, u, v);
  return {cage.x + mapped.x * cage.width, cage.y + mapped.y * cage.height};
}
}  // namespace vecto::core
