#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/projective_transform.hpp"
#include "vecto/core/length_unit.hpp"

#include <span>

namespace vecto::core {

struct SpatialPoint final {
  double x{}, y{}, z{};
  friend bool operator==(SpatialPoint, SpatialPoint) = default;
};
struct SpatialMatrix final {
  std::array<double, 16> m{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
  [[nodiscard]] SpatialPoint map(SpatialPoint p) const noexcept;
  friend bool operator==(const SpatialMatrix&, const SpatialMatrix&) = default;
};
[[nodiscard]] SpatialMatrix compose(SpatialMatrix a, SpatialMatrix b) noexcept;
// Where a world point reads a curve in its own plane: `plane_from_world` gives the curve's
// local XY and, as Z, the height off the plane in Field-local units; `field_from_plane` takes
// that XY to the Field-local coordinates its Radius is measured in.
struct SpatialPathFrame final {
  SpatialMatrix plane_from_world;
  AffineTransform field_from_plane;
  // Where the curve's local Z axis lands in the plane frame: a 3D Spline point (x, y, z) sits
  // over (x + z * depth[0], y + z * depth[1]) at height z * depth[2] (docs/features/splines-3d.md).
  std::array<double, 3> depth{0, 0, 1};
  friend bool operator==(const SpatialPathFrame&, const SpatialPathFrame&) = default;
};
[[nodiscard]] SpatialMatrix spatial_matrix(AffineTransform value) noexcept;
[[nodiscard]] SpatialMatrix spatial_matrix(const TransformIntent& value) noexcept;
// Depth of a generated member (Cloner clone): Position Z, Rotation X/Y and Scale Z on
// top of its planar placement. `enabled` and `origin_z` are unused here.
[[nodiscard]] bool has_depth(const SpatialTransformIntent& depth) noexcept;
// Adds `step` to `total`: positions and rotations add, Scale Z multiplies.
void add_depth(SpatialTransformIntent& total, const SpatialTransformIntent& step) noexcept;
// The member's placement inside a 3D Layer: its planar placement rotated and scaled like
// an object (Z, then Y, then X about the member origin) and moved by Position Z.
// Without depth this is exactly spatial_matrix(placement).
[[nodiscard]] SpatialMatrix member_spatial(AffineTransform placement,
                                           const SpatialTransformIntent& depth) noexcept;
[[nodiscard]] std::optional<SpatialMatrix> inverse(SpatialMatrix value) noexcept;
[[nodiscard]] bool rigid(SpatialMatrix value) noexcept;
[[nodiscard]] bool spatial_eligible(const Document&, const Uuid&) noexcept;
[[nodiscard]] bool spatial_inherited(const Document&, const Uuid&) noexcept;
// Artboard-local: workspace layout is deliberately excluded.
[[nodiscard]] std::optional<SpatialMatrix> spatial_world(const Document&, const Uuid&);
[[nodiscard]] const CameraIntent* camera_of(const Document&, const Uuid&) noexcept;
[[nodiscard]] CameraIntent* mutable_camera_of(Document&, const Uuid&) noexcept;
[[nodiscard]] std::optional<AnimationValue> camera_property_value(
    const Document&, const Uuid&, std::string_view) noexcept;
[[nodiscard]] bool set_camera_property(Document&, const Uuid&, std::string_view,
                                       const AnimationValue&) noexcept;
[[nodiscard]] inline bool spatial_property(std::string_view id) noexcept {
  return id == kSpatialEnabled || id == kCameraProjection || id == kCameraDepthOfField || id == kCameraLensModel ||
      id == kCameraBokeh ||
      spatial_number(id) || camera_number(id);
}
[[nodiscard]] bool valid_camera_scene(const Document&, std::string* error = nullptr);

struct CameraView final {
  CameraIntent lens;
  SpatialMatrix world_to_view;
  double width{}, height{};
  bool clip_depth{true}; // False for the implicit front view, which composes every depth.
  [[nodiscard]] double near_depth() const noexcept { return length_to_pixels(lens.near_clip, LengthUnit::centimeters); }
  [[nodiscard]] double far_depth() const noexcept { return length_to_pixels(lens.far_clip, LengthUnit::centimeters); }
  // Homogeneous source plane -> artboard pixels; clipping is a separate step.
  [[nodiscard]] ProjectiveTransform project(SpatialMatrix plane_to_view) const noexcept;
};
// The pixel mapping of a CameraView, which project() composes and ray generators
// invert. A view-space point (x, y, z) lands on artboard pixels
// (fx*x/z + cx, fy*y/z + cy) in perspective and (fx*x + cx, fy*y + cy) in
// orthographic projection; view +Z points away from the camera.
struct CameraIntrinsics final {
  bool orthographic{};
  double fx{}, fy{}, cx{}, cy{};
  friend bool operator==(const CameraIntrinsics&, const CameraIntrinsics&) = default;
};
[[nodiscard]] CameraIntrinsics camera_intrinsics(const CameraView&) noexcept;
// Disposable per-editor view. Never an authored camera or an export override.
struct EditorCameraView final { Uuid artboard; CameraView camera; };
[[nodiscard]] CameraView navigation_camera_view(CameraView, SpatialPoint pivot) noexcept;
[[nodiscard]] CameraView orbit_camera_view(CameraView, SpatialPoint pivot,
                                          double yaw_degrees, double pitch_degrees) noexcept;
// Delta is in artboard pixels at the pivot's depth, before canvas pan/zoom.
[[nodiscard]] CameraView pan_camera_view(CameraView, SpatialPoint pivot, Point delta) noexcept;
[[nodiscard]] CameraView dolly_camera_view(CameraView, SpatialPoint pivot, double factor) noexcept;
[[nodiscard]] CameraView fly_camera_view(CameraView, SpatialPoint local_motion,
                                        double yaw_degrees = 0, double pitch_degrees = 0) noexcept;
[[nodiscard]] std::optional<CameraView> output_camera_view(
    const Document&, const ArtboardIntent&, std::string* error = nullptr);
// Finishes duplicating artboard `source` as `copy` once its children `roots` are copied there as
// `copies` (same order): the copy takes the source's sequence (editorial container and markers) and
// state (visibility, locks), and its output camera is the copy of the source's (create_artboard_after
// copies settings only).
[[nodiscard]] bool copy_artboard_identity(Document&, const Uuid& source, const Uuid& copy,
                                          std::span<const Uuid> roots, std::span<const Uuid> copies);

} // namespace vecto::core
