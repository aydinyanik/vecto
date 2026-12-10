#pragma once
// Surface (planar) tracks: four corners of a plane in source pixels, tracked through the plane's
// homography. The corners say where artwork goes; the separate tracking region (and an optional
// exclusion) says which pixels carry the motion. Both polygons live in surface UV, where the unit
// square is the corner quad, so they move with the plane on every frame.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/projective_transform.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core {
// Corner order: top-left, top-right, bottom-right, bottom-left (source px).
using SurfaceQuad = std::array<Point, 4>;
// The per-track motion model of the fit (a job setting for the next run).
enum class SurfaceMotionModel : std::uint8_t { translation, similarity, affine, perspective };
inline constexpr std::size_t kSurfacePolygonLimit = 256; // vertices per region/exclusion polygon
inline constexpr double kSurfaceRegionMargin = .1; // default region: the corner quad grown by this much UV on every side
inline constexpr double kSurfaceUvLimit = 64; // region vertices stay within this UV range
struct SurfaceTrackSettings final {
  std::vector<Point> region; // tracking region, surface UV, >= 3 vertices
  std::vector<Point> exclusion; // cut out of the region (reflective or moving areas), surface UV; empty: none
  SurfaceMotionModel model{SurfaceMotionModel::perspective};
  friend bool operator==(const SurfaceTrackSettings&, const SurfaceTrackSettings&) = default;
};
// The corner quad expanded by kSurfaceRegionMargin.
[[nodiscard]] std::vector<Point> default_surface_region();
[[nodiscard]] SurfaceTrackSettings default_surface_settings();
[[nodiscard]] bool valid_surface_settings(const SurfaceTrackSettings&) noexcept;
// Unit square -> quad (none: degenerate). surface_uv is its inverse.
[[nodiscard]] std::optional<ProjectiveTransform> surface_homography(const SurfaceQuad&) noexcept;
[[nodiscard]] std::optional<Point> surface_uv(const SurfaceQuad&, Point source) noexcept;
// The quad's projective centre (the image of the surface's own centre, where its diagonals
// cross): a surface track's sample position, so point consumers follow the plane's centre.
[[nodiscard]] Point surface_centre(const SurfaceQuad&) noexcept;
// Finite, strictly convex, clockwise on screen (y down: TL, TR, BR, BL; a counter-clockwise quad
// would mirror the surface's UV) and an area of at least 16 px^2. Corners may lie outside the frame
// of a width x height source, up to one frame size beyond it.
[[nodiscard]] bool surface_quad_usable(const SurfaceQuad&, double width, double height) noexcept;
// A counter-clockwise quad in clockwise order, its first corner kept (picked TL, BL, BR, TR reads as
// TL, TR, BR, BL); any other quad unchanged.
[[nodiscard]] SurfaceQuad clockwise_surface(const SurfaceQuad&) noexcept;
// The interior grid of `divisions` cells per side: the lines u = i / divisions and v = i / divisions
// (0 < i < divisions) mapped through the surface homography, so under perspective they are the
// plane's own grid (not evenly spaced on screen). Empty for a degenerate quad.
[[nodiscard]] std::vector<std::array<Point, 2>> surface_grid_lines(const SurfaceQuad&, int divisions);
[[nodiscard]] SurfaceQuad translated_surface(const SurfaceQuad&, Point delta) noexcept;
// A polygon's vertices mapped from UV to source px through the quad (unmappable vertices skipped).
[[nodiscard]] std::vector<Point> surface_polygon_source(const SurfaceQuad&, const std::vector<Point>& uv);
[[nodiscard]] std::string_view surface_model_name(SurfaceMotionModel) noexcept;
[[nodiscard]] std::optional<SurfaceMotionModel> surface_model_of_name(std::string_view) noexcept;
} // namespace vecto::core
