#pragma once

#include "vecto/core/evaluator.hpp"
#include "vecto/core/spatial.hpp"

namespace vecto::core {
struct SpatialLens; // camera_lens.hpp
// Thin-lens blur of one planar card. Depth is analytic over the plane, so the
// renderer evaluates it per pixel without a depth buffer or readback.
struct SpatialDepthOfField final {
  // Output-world point (x, y) -> view depth = dot(numerator, xy1) / dot(denominator, xy1).
  std::array<double, 3> numerator{}, denominator{};
  double focus{};
  // Circle-of-confusion diameter in output-world units:
  // scale * |depth - focus| / (perspective ? depth : 1).
  double scale{};
  bool perspective{};
  double minimum{}, maximum{}; // Diameter range over the visible card.
};
struct SpatialCard final {
  SpatialMatrix source_world_to_view;
  ProjectiveTransform source_world_to_output_world;
  std::vector<SpatialPoint> clipped_polygon; // Camera space, clipped before division.
  Rect source_bounds, source_visual_bounds;
  CameraView camera;
  AffineTransform board_to_world;
  bool source_visible{true}; // Sampled external visibility survives editor-camera reprojection.
  std::optional<SpatialDepthOfField> depth_of_field; // Absent: camera has none or card is sharp.
  // The camera's lens distortion in output-world pixels (TRACK-004; camera_lens.hpp), shared by the
  // camera's cards: the renderer redistorts the card's ideal projection with it, hit tests undo it.
  // Null: a pinhole camera (or a free editor view).
  std::shared_ptr<const SpatialLens> lens;
};
// Gaussian sigma per unit of circle-of-confusion diameter (uniform disc variance).
inline constexpr double kDepthOfFieldSigma = 0.35355339059327373;
// Clamped to the card's visible range; off-plane halo pixels never exceed it.
[[nodiscard]] double spatial_blur_diameter(const SpatialDepthOfField&, Point world) noexcept;
// Fragment clip that leaves room for blur: outline edges move outward by `outset`,
// depth-split edges stay exact so the pieces of one card tile without overlap.
[[nodiscard]] std::vector<Point> spatial_fragment_clip(const SpatialFragment&, double outset);
void restore_spatial_sources(EvaluatedScene&);
// A traced card's source raster draws its flat source artwork, which may lie off its artboard (a camera shows it
// on the plate from there; a lens camera even from beyond the frame, TRACK-004 WRAP-B fix). The boards keep their
// colour and placement but grow to cover the workspace rectangle `source`, so they never clip it.
void expose_spatial_sources(EvaluatedScene&, Rect source);
[[nodiscard]] std::optional<std::string> project_spatial_scene(const Document&, EvaluatedScene&);
[[nodiscard]] std::optional<std::string> reproject_spatial_scene(EvaluatedScene&, const EditorCameraView&);
[[nodiscard]] std::optional<Point> spatial_unproject(const DrawItem&, Point world) noexcept;
[[nodiscard]] std::optional<SpatialPoint> spatial_orbit_pivot(const DrawItem&, Point world) noexcept;
[[nodiscard]] bool spatial_contains(const DrawItem&, Point world) noexcept;
} // namespace vecto::core
