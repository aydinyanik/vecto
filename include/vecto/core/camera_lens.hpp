#pragma once
// The native camera's lens distortion as a calibrated lens (TRACK-004; motion-tracking.md 11.4, 12.2).
//
// A perspective camera's distortion terms (camera_intent.hpp) act in its focal-normalised view
// coordinates: x = (ideal - c) / f with the view's pixel focal length f and the principal point c that
// its film offsets place (camera_intrinsics). In artboard pixels that is a circular TrackingLens; 3-D
// artwork projected through the camera is the ideal (pinhole) image and is redistorted once, after the
// projection, with the shared equation (lens_model.hpp), while the footage stays as shot (3-D Layers
// trace the same distortion with distorted primary rays: solid/render/ray_camera.hpp):
//   Solved camera -> ideal-domain artwork render -> calibrated distortion -> composite over the plate.
// The redistortion's optical reference is the camera's frame (focal length and principal point), never
// the bounds of individual artwork.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/lens_distortion.hpp"
#include "vecto/core/tracking_lens.hpp"
#include <memory>
#include <optional>
#include <string>

namespace vecto::core {
struct CameraView;
struct CameraIntent;
class Document;
struct Uuid;
// The lens `view` images its artboard through, in artboard pixels. None for the pinhole lens and for
// orthographic projection (no distortion applies).
[[nodiscard]] std::optional<TrackingLens> camera_view_lens(const CameraView&) noexcept;
// A lens carried into another pixel space through an affine map (output world: the artboard's
// board-to-world placement; device pixels: the canvas matrix). None for a singular map.
[[nodiscard]] std::optional<TrackingLens> lens_through_affine(const TrackingLens&, const AffineTransform&) noexcept;
// The exact Lens Distortion effect adapter (spec 12.2): the effect's normalisation (reference bounds,
// lens scale, squeeze, field of view, output scale) set so that its Distort direction applies the circular
// `lens` in the same pixel space: unit = focal (a square reference of side 2 f about the principal
// point), a 90-degree field-of-view normalisation for the fisheye projections with the output scale and
// coefficients rescaled by its norm n (k_i n^2i, p_i n). None for a non-circular lens.
struct CameraLensEffect final {
  LensDistortionSettings settings;
  Rect reference;
};
[[nodiscard]] std::optional<CameraLensEffect> camera_lens_effect(const TrackingLens&) noexcept;
// The adapter's fisheye normalisation n for a model (1 for brown-conrady-1).
[[nodiscard]] double camera_lens_effect_norm(LensModelKind) noexcept;

// A camera's lens in output-world pixels (its cards' coordinate space: board_to_world of the artboard
// pixels), shared by every card the camera projects (SpatialCard::lens), with its invertible domain.
struct SpatialLens final {
  TrackingLens lens;     // circular, output-world pixels
  double ideal_limit{};  // lens_ideal_limit (ideal normalised radius)
  [[nodiscard]] Point distort(Point ideal) const noexcept;
  // None outside the invertible domain (nothing of the ideal image lands there).
  [[nodiscard]] std::optional<Point> undistort(Point raw) const noexcept;
  // The distorted region's bounds of an ideal rectangle: its boundary sampled up to the domain's limit (where
  // the path tracer's rays end), outset by the curvature measured between the samples.
  [[nodiscard]] Rect distorted_bounds(Rect ideal) const noexcept;
};
// Null for a camera without distortion (or one the board placement cannot carry: not a similarity).
[[nodiscard]] std::shared_ptr<const SpatialLens> spatial_lens(const CameraView&, const AffineTransform& board_to_world);

// What a camera's lens cannot do on its artboard, in plain words for its Lens Distortion fold (empty:
// nothing to report; TRACK-004 T4a fix m4, m5): a lens that bends the frame's corners past its
// invertible range (3-D artwork there is not drawn) and an artboard placement that is not a similarity
// (3-D cards and particles are drawn without the lens; 3-D Layers trace their distorted rays in
// artboard pixels and keep it: WRAP-B). `drawn`: the camera's lens as the frame draws it (graph writes,
// e.g. a Solved Camera's, live only in the evaluated scene); null: the camera's intent in `doc`.
[[nodiscard]] std::string camera_lens_diagnostic(const Document& doc, const Uuid& camera, const CameraIntent* drawn = nullptr);
} // namespace vecto::core
