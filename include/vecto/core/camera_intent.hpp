#pragma once

#include "vecto/core/lens_model.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace vecto::core {

// Extra axes of the shared transform, never a second authority for XY/Z rotation.
struct SpatialTransformIntent final {
  bool enabled{};
  double position_z{};
  double rotation_x{};
  double rotation_y{};
  double scale_z{1.0};
  double origin_z{};
  friend bool operator==(const SpatialTransformIntent&, const SpatialTransformIntent&) = default;
};

enum class CameraProjection : std::uint8_t { perspective, orthographic };
// Out-of-focus footprint: the Gaussian of the disc's variance, or the iris shape (Blades,
// Curvature, Rotation, Aspect). Cards keep the Gaussian; 3D particles read both.
enum class CameraBokeh : std::uint8_t { gaussian, aperture };
inline constexpr int kCameraMaximumBlades = 16;
struct CameraIntent final {
  CameraProjection projection{CameraProjection::perspective};
  double focal_length{35.0}; // Millimeters, as in Alembic CameraSample.
  double horizontal_aperture{3.6}; // Sensor / film gate in centimeters.
  double vertical_aperture{2.4};
  double horizontal_film_offset{};
  double vertical_film_offset{};
  double lens_squeeze_ratio{1.0};
  double overscan_left{}, overscan_right{}, overscan_top{}, overscan_bottom{};
  double orthographic_height{1080.0};
  double near_clip{0.001};
  double far_clip{1000000.0};
  // Lens distances are centimeters; spatial transforms use logical document pixels.
  bool depth_of_field{};
  double focus_distance{1000.0};
  double f_stop{5.6}; // Focal length / effective entrance-pupil diameter.
  // The iris (the Depth of Field FX's shape): below 3 Blades a circle; sides run from straight
  // (Curvature 0) to the circle (1); Rotation in degrees clockwise, 0 has a corner pointing up;
  // Aspect (width over height, fixed to the image) narrows one axis, never widens the other.
  CameraBokeh bokeh{CameraBokeh::gaussian};
  double aperture_blades{0};
  double blade_curvature{0.3};
  double aperture_rotation{0};
  double aperture_aspect{1};
  // Lens distortion (TRACK-004; lens_model.hpp): the shared equation in the camera's focal-normalised
  // view coordinates, about the principal point the film offsets place. Perspective projection only;
  // 3-D artwork drawn through the camera is redistorted with it (camera_lens.hpp). The pinhole default
  // (Brown–Conrady, every term 0) changes nothing.
  LensModelKind lens_model{LensModelKind::brown_conrady};
  double distortion_k1{}, distortion_k2{}, distortion_k3{}, distortion_p1{}, distortion_p2{};
  [[nodiscard]] LensTerms distortion() const noexcept {
    return {distortion_k1, distortion_k2, distortion_k3, distortion_p1, distortion_p2};
  }
  friend bool operator==(const CameraIntent&, const CameraIntent&) = default;
};

inline constexpr std::string_view kSpatialEnabled = "spatial.enabled";
inline constexpr std::string_view kCameraProjection = "camera.projection";
inline constexpr std::string_view kCameraDepthOfField = "camera.depth_of_field";
inline constexpr std::string_view kCameraLensModel = "camera.lens_model";
inline constexpr std::string_view kCameraBokeh = "camera.bokeh";
inline constexpr std::string_view kCameraBokehGaussian = "gaussian";
inline constexpr std::string_view kCameraBokehAperture = "aperture";
struct SpatialNumberSpec final {
  std::string_view id, label;
  double SpatialTransformIntent::* member;
  double initial, minimum, maximum;
};
inline constexpr std::array kSpatialNumbers{
  SpatialNumberSpec{"transform.position.z", "Position Z", &SpatialTransformIntent::position_z, 0, -1e8, 1e8},
  SpatialNumberSpec{"transform.rotation.x", "Rotation X", &SpatialTransformIntent::rotation_x, 0, -1e8, 1e8},
  SpatialNumberSpec{"transform.rotation.y", "Rotation Y", &SpatialTransformIntent::rotation_y, 0, -1e8, 1e8},
  SpatialNumberSpec{"transform.scale.z", "Scale Z", &SpatialTransformIntent::scale_z, 1, -1e6, 1e6},
  SpatialNumberSpec{"transform.origin.z", "Origin Z", &SpatialTransformIntent::origin_z, 0, -1e8, 1e8},
};
struct CameraNumberSpec final {
  std::string_view id, label;
  double CameraIntent::* member;
  double initial, minimum, maximum;
  double step{1.0};
  bool held{}; // Step-animated: each key holds until the next (Blades).
};
inline constexpr std::array kCameraNumbers{
  CameraNumberSpec{"camera.focal_length", "Focal length (mm)", &CameraIntent::focal_length, 35, 0.1, 1e5},
  CameraNumberSpec{"camera.horizontal_aperture", "Sensor X (cm)", &CameraIntent::horizontal_aperture, 3.6, 0.001, 1e4, 0.1},
  CameraNumberSpec{"camera.vertical_aperture", "Sensor Y (cm)", &CameraIntent::vertical_aperture, 2.4, 0.001, 1e4, 0.1},
  CameraNumberSpec{"camera.horizontal_film_offset", "Shift X (cm)", &CameraIntent::horizontal_film_offset, 0, -1e4, 1e4, 0.01},
  CameraNumberSpec{"camera.vertical_film_offset", "Shift Y (cm)", &CameraIntent::vertical_film_offset, 0, -1e4, 1e4, 0.01},
  CameraNumberSpec{"camera.lens_squeeze_ratio", "Lens squeeze", &CameraIntent::lens_squeeze_ratio, 1, 0.01, 100, 0.01},
  CameraNumberSpec{"camera.overscan_left", "Overscan left", &CameraIntent::overscan_left, 0, 0, 10, 0.01},
  CameraNumberSpec{"camera.overscan_right", "Overscan right", &CameraIntent::overscan_right, 0, 0, 10, 0.01},
  CameraNumberSpec{"camera.overscan_top", "Overscan top", &CameraIntent::overscan_top, 0, 0, 10, 0.01},
  CameraNumberSpec{"camera.overscan_bottom", "Overscan bottom", &CameraIntent::overscan_bottom, 0, 0, 10, 0.01},
  CameraNumberSpec{"camera.orthographic_height", "Orthographic height", &CameraIntent::orthographic_height, 1080, 0.01, 1e8},
  CameraNumberSpec{"camera.near_clip", "Near (cm)", &CameraIntent::near_clip, 0.001, 0.001, 1e8, 0.001},
  CameraNumberSpec{"camera.far_clip", "Far (cm)", &CameraIntent::far_clip, 1e6, 0.002, 1e9},
  CameraNumberSpec{"camera.focus_distance", "Focus distance (cm)", &CameraIntent::focus_distance, 1000, 0.01, 1e8},
  CameraNumberSpec{"camera.f_stop", "F-stop", &CameraIntent::f_stop, 5.6, 0.1, 256, 0.1},
  CameraNumberSpec{"camera.aperture_blades", "Blades", &CameraIntent::aperture_blades, 0, 0, kCameraMaximumBlades, 1, true},
  CameraNumberSpec{"camera.blade_curvature", "Curvature", &CameraIntent::blade_curvature, 0.3, 0, 1, 0.01},
  CameraNumberSpec{"camera.aperture_rotation", "Rotation", &CameraIntent::aperture_rotation, 0, -360, 360, 1},
  CameraNumberSpec{"camera.aperture_aspect", "Aspect", &CameraIntent::aperture_aspect, 1, 0.25, 4, 0.01},
  CameraNumberSpec{"camera.distortion_k1", "K1", &CameraIntent::distortion_k1, 0, -kLensRadialLimit, kLensRadialLimit, 0.001},
  CameraNumberSpec{"camera.distortion_k2", "K2", &CameraIntent::distortion_k2, 0, -kLensRadialLimit, kLensRadialLimit, 0.001},
  CameraNumberSpec{"camera.distortion_k3", "K3", &CameraIntent::distortion_k3, 0, -kLensRadialLimit, kLensRadialLimit, 0.001},
  CameraNumberSpec{"camera.distortion_p1", "P1", &CameraIntent::distortion_p1, 0, -kLensTangentialLimit, kLensTangentialLimit, 0.0001},
  CameraNumberSpec{"camera.distortion_p2", "P2", &CameraIntent::distortion_p2, 0, -kLensTangentialLimit, kLensTangentialLimit, 0.0001},
};
// The lens distortion rows (the Camera's Lens Distortion fold).
[[nodiscard]] constexpr bool camera_distortion_property(std::string_view id) noexcept {
  return id == kCameraLensModel || id.starts_with("camera.distortion_");
}
inline const SpatialNumberSpec* spatial_number(std::string_view id) noexcept {
  for (const auto& spec : kSpatialNumbers) if (spec.id == id) return &spec;
  return nullptr;
}
inline const CameraNumberSpec* camera_number(std::string_view id) noexcept {
  for (const auto& spec : kCameraNumbers) if (spec.id == id) return &spec;
  return nullptr;
}
inline bool valid_spatial(const SpatialTransformIntent& value) noexcept {
  for (const auto& spec : kSpatialNumbers) {
    const double n = value.*spec.member;
    if (!std::isfinite(n) || n < spec.minimum || n > spec.maximum) return false;
  }
  return true;
}
// Why `value` is not a valid camera, for the refused edit's message; empty when it is.
inline std::string_view camera_refusal(const CameraIntent& value) noexcept {
  for (const auto& spec : kCameraNumbers) {
    const double n = value.*spec.member;
    if (!std::isfinite(n) || n < spec.minimum || n > spec.maximum) return "A lens value is outside its range";
  }
  if (!(value.far_clip > value.near_clip)) return "Near must be smaller than Far";
  if (value.depth_of_field && !(value.focus_distance > value.focal_length / 10.0))
    return "With Depth of Field on, Focus distance (cm) must be greater than the focal length (a tenth of it in mm)";
  return {};
}
inline bool valid_camera(const CameraIntent& value) noexcept {
  if (value.projection != CameraProjection::perspective && value.projection != CameraProjection::orthographic) return false;
  // The distortion terms' limits are their kCameraNumbers ranges below.
  if (static_cast<std::size_t>(value.lens_model) >= kLensModelIds.size()) return false;
  if (value.bokeh != CameraBokeh::gaussian && value.bokeh != CameraBokeh::aperture) return false;
  if (value.aperture_blades != std::floor(value.aperture_blades)) return false;
  for (const auto& spec : kCameraNumbers) {
    const double n = value.*spec.member;
    if (!std::isfinite(n) || n < spec.minimum || n > spec.maximum) return false;
  }
  return value.far_clip > value.near_clip &&
      (!value.depth_of_field || value.focus_distance > value.focal_length / 10.0);
}

} // namespace vecto::core
