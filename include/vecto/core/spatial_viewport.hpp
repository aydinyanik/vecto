#pragma once
#include "vecto/core/spatial_scene.hpp"
#include <cstdint>
#include <span>

namespace vecto::core {
// All 3D positions are artboard-local; overlay points are logical viewport pixels.
struct SpatialBounds final {
  SpatialPoint minimum, maximum;
  [[nodiscard]] SpatialPoint center() const noexcept;
};
[[nodiscard]] std::optional<SpatialBounds> spatial_selection_bounds(
    const Document&, const EvaluatedScene&, const Uuid& artboard, std::span<const Uuid> selection);
[[nodiscard]] std::optional<Point> project_spatial_point(const CameraView&, SpatialPoint) noexcept;
// What the view draws a 3-D point at (artboard pixels): the pinhole projection redistorted by the
// view's lens (camera_view_lens: the renderer's equation and invertible domain; TRACK-004). Every
// overlay drawn over 3-D artwork uses it (selection outlines, move gizmos, 3-D group markers,
// catcher/light outlines, camera markers), so it sits on the drawn artwork. None behind the camera,
// outside the clip range or where the lens draws nothing (beyond its domain). Equal to
// project_spatial_point for a view without a lens.
[[nodiscard]] std::optional<Point> project_spatial_view_point(const CameraView&, SpatialPoint) noexcept;
// The ideal (pinhole) artboard pixel of a drawn one: the lens undone (identity without a lens; none
// where the lens draws nothing). Pointer gestures over lens-drawn artwork go through it.
[[nodiscard]] std::optional<Point> spatial_view_ideal_point(const CameraView&, Point drawn) noexcept;
// A placed card's outline as drawn: the corners of its local rectangle (`world`: its spatial world)
// through the view, in output-world pixels (`board_to_world`); none when a corner is not drawn.
[[nodiscard]] std::optional<std::array<Point, 4>> spatial_card_outline(const CameraView&, const SpatialMatrix& world, Rect local,
                                                                        const AffineTransform& board_to_world) noexcept;
[[nodiscard]] CameraView frame_spatial_bounds(CameraView, const SpatialBounds&, double padding = 1.2,
                                             bool preserve_lens = false) noexcept;
// Outward direction of the face being viewed. Y is down, +Z points into the front view.
[[nodiscard]] CameraView orient_spatial_view(CameraView, SpatialPoint pivot, SpatialPoint outward) noexcept;

struct ViewOrientationAxis final {
  Point center;
  SpatialPoint normal;
  double depth{};
  unsigned axis{};
  bool positive{};
  friend bool operator==(const ViewOrientationAxis&, const ViewOrientationAxis&) = default;
};
enum class SpatialViewControl { none, dolly, pan, camera, camera_lock, path_tracer, gizmo_space, view_settings };
struct ViewOrientationGizmo final {
  Point center;
  std::array<ViewOrientationAxis, 6> axes{}; // Back to front, including negative ends.
  // Dolly, pan, camera menu, camera lock, path tracer, gizmo space, view settings (cogwheel).
  std::array<Point, 7> controls{};
  bool camera_available{}, camera_locked{};
  // Transient per-canvas preview state, never document intent.
  bool path_tracer_available{}, path_tracer_on{};
  bool gizmo_local{};  // The transform gizmo uses the active object's own axes (W).
  // The 3D Preview shows only the first controls (Dolly and Pan), without the axes.
  bool show_axes{true};
  unsigned control_count{7};
  friend bool operator==(const ViewOrientationGizmo&, const ViewOrientationGizmo&) = default;
};
[[nodiscard]] ViewOrientationGizmo make_view_orientation_gizmo(const CameraView&, Point center) noexcept;
[[nodiscard]] std::optional<SpatialPoint> hit_view_orientation_gizmo(const ViewOrientationGizmo&, Point) noexcept;
[[nodiscard]] SpatialViewControl hit_spatial_view_control(const ViewOrientationGizmo&, Point) noexcept;

// The transform gizmo of a 3-D selection, in logical viewport pixels. Which handles it shows
// is the canvas's transient choice (V, R and S): Move, Rotate, Scale, or All of them.
// Handles: 1..3 move along an axis, 4..6 move in a plane, 7 camera-facing free move,
// 8..10 scale along an axis, 11 uniform scale, 12..14 rotate about an axis, 15 rotate
// about the view axis (screen space), 18..20 scale in a plane (XY, XZ, YZ). 16 and 17 are
// the pointer-anywhere Scale and Rotate shortcut gestures, which have no drawn handle.
enum class SpatialGizmoMode : std::uint8_t { move, rotate, scale, all };
// The gizmo's X, Y and Z directions in artboard space (unit and orthogonal): the artboard's own
// axes in World mode, the active object's in Local mode (the canvas's transient choice, W).
using SpatialFrame = std::array<SpatialPoint, 3>;
inline constexpr SpatialFrame kSpatialWorldFrame{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
// The orthonormal frame of a spatial world matrix's axes (X kept, Y made orthogonal to it, Z
// their cross product on the side of the matrix's Z); the world frame when they are degenerate.
[[nodiscard]] SpatialFrame spatial_local_frame(const SpatialMatrix& world) noexcept;
inline constexpr unsigned kSpatialMoveFree = 7;
inline constexpr unsigned kSpatialScaleAxis = 8;
inline constexpr unsigned kSpatialScaleUniform = 11;
inline constexpr unsigned kSpatialRotateAxis = 12;
inline constexpr unsigned kSpatialRotateView = 15;
inline constexpr unsigned kSpatialScaleShortcut = 16;
inline constexpr unsigned kSpatialRotateShortcut = 17;
inline constexpr unsigned kSpatialScalePlane = 18;
[[nodiscard]] constexpr bool spatial_move_handle(unsigned handle) noexcept {
  return handle >= 1 && handle <= kSpatialMoveFree;
}
[[nodiscard]] constexpr bool spatial_scale_handle(unsigned handle) noexcept {
  return (handle >= kSpatialScaleAxis && handle <= kSpatialScaleUniform) || handle == kSpatialScaleShortcut ||
      (handle >= kSpatialScalePlane && handle < kSpatialScalePlane + 3);
}
[[nodiscard]] constexpr bool spatial_rotate_handle(unsigned handle) noexcept {
  return (handle >= kSpatialRotateAxis && handle <= kSpatialRotateView) || handle == kSpatialRotateShortcut;
}

struct SpatialMoveGizmo final {
  static constexpr unsigned kRingSegments = 64;
  SpatialGizmoMode mode{SpatialGizmoMode::all};
  Point origin;
  std::array<Point, 3> axes;
  std::array<bool, 3> visible{};
  std::array<std::array<Point, 4>, 3> planes{}; // XY, XZ, YZ
  std::array<Point, 3> scales{};                 // Axis scale handle centers (the arrow tips in Scale).
  // Rotation rings about X, Y and Z. A point is drawn and hit only on the half facing the
  // camera; a ring seen edge-on has no front points.
  std::array<std::array<Point, kRingSegments>, 3> rings{};
  std::array<std::array<bool, kRingSegments>, 3> ring_front{};
  double view_ring{};  // Screen radius of the view-axis rotation circle.
  double scale_ring{}; // Screen radius of the uniform scale circle.
  friend bool operator==(const SpatialMoveGizmo&, const SpatialMoveGizmo&) = default;
};
[[nodiscard]] std::optional<SpatialMoveGizmo> make_spatial_move_gizmo(
    const CameraView&, SpatialPoint pivot, AffineTransform board_to_world, const CanvasProjection&,
    SpatialGizmoMode = SpatialGizmoMode::all, const SpatialFrame& = kSpatialWorldFrame) noexcept;
[[nodiscard]] unsigned hit_spatial_move_gizmo(const SpatialMoveGizmo&, Point) noexcept;
[[nodiscard]] std::optional<SpatialPoint> spatial_move_delta(const CameraView&, SpatialPoint pivot,
    unsigned handle, Point start_board_pixel, Point current_board_pixel,
    const SpatialFrame& = kSpatialWorldFrame) noexcept;
// The artboard-space direction the view looks along (away from the camera).
[[nodiscard]] SpatialPoint spatial_view_forward(const CameraView&) noexcept;
// +1 when a positive rotation about `axis` through `pivot` turns clockwise on screen (the
// pointer angle in Y-down viewport pixels grows), -1 when it turns counterclockwise.
[[nodiscard]] double spatial_rotation_screen_turn(const CameraView&, SpatialPoint pivot, SpatialPoint axis,
    AffineTransform board_to_world, const CanvasProjection&) noexcept;
// The linear map of a rotation by `radians` about a unit artboard-space axis (right-handed in
// Vecto's Y-down space: a positive turn about Z takes +X towards +Y, as authored Rotation).
[[nodiscard]] SpatialMatrix spatial_axis_rotation(SpatialPoint axis, double radians) noexcept;
} // namespace vecto::core
