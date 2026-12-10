#pragma once
// API-045 motion tracking beyond point tracks (docs/slices/API-045-tracking-solve.md): a side-effect free read of a
// Motion Tracker's analysis inputs (solve settings, known lens, masks, scene alignment, surfaces) and its accepted
// camera solve (outcome, diagnostics, solved cameras, landmarks); one native TrackingCommands command per edit over
// explicit IDs (surfaces, masks, lens, solve settings, scene alignment and placement, pins, repair); and the start of a
// Camera Track / Solve / Refine run (the desktop's tracking timer accepts it as one step). The Dense Point Cloud
// (TRACK-005) shares both paths: its settings are one more edit kind and its job one more camera action.
#include "vecto/core/automation_tracking.hpp"
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/dense_cloud_settings.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/tracking_masks.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kTrackingSolveCameras = 240, kTrackingSolveLandmarks = 512, kTrackingSurfaceVertices = 256;

struct TrackingSolveCameraView final {
  std::int64_t pts{};
  std::int32_t frame{-1};  // the first timeline frame showing it (-1: none)
  std::array<double, 3> center{};
  std::array<double, 4> rotation{1, 0, 0, 0};
  double error{}, coverage{};
  std::uint32_t observations{};
};
struct TrackingSolveLandmarkView final {
  std::string track, name, state;
  std::array<double, 3> position{};
  double error{}, max_error{};
  bool manual{};
};
struct TrackingSurfaceView final {
  std::string track, name, model;
  std::vector<Point> region, exclusion;
};
struct TrackingSolveView final {
  std::uint64_t revision{};
  std::string outcome, mode, message;
  bool outdated{}, lens_supplied{}, refined{};
  TrackingLens lens;
  CameraSolveDiagnostics diagnostics;
  double scene_scale{1};
  std::array<double, 3> scene_origin{};
  std::size_t unsolved{}, camera_count{}, landmark_count{};
  std::vector<TrackingSolveCameraView> cameras;
  std::vector<TrackingSolveLandmarkView> landmarks;
};
struct TrackingSolveDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::string tracker, solve_status, scene_status, solved_camera;
  std::string layer_3d;  // the tracker's picked 3D Layer (empty: the artboard's, made when needed)
  CameraSolveSettings settings;
  TrackingAutoMasks auto_masks{TrackingAutoMasks::off};
  std::string auto_masks_unavailable;  // why Auto Masks (Off: any mode) cannot run here; empty when it can
  DenseCloudSettings dense;  // the Dense Point Cloud job's settings
  TrackingLens lens;
  std::vector<std::pair<std::string, std::string>> masks;  // shape (empty: placeholder), mode
  CameraSceneAlignment scene;
  std::vector<TrackingSurfaceView> surfaces;
  std::optional<TrackingSolveView> solve;
  bool running{}, truncated{};
  bool dense_running{};  // this tracker's Dense Point Cloud runs or waits for its placement
  AutomationState state;
};

enum class TrackingSolveEditKind {
  solve_settings, lens, add_masks, set_mask_shape, mask_mode, move_mask, remove_masks, holdout, add_surface,
  key_surfaces, surface_settings, surface_region, pin_surface, snap_surface, stabilize_perspective, scene_ground,
  scene_directions, scene_origin, known_distance, scene_distance, reset_scene, place_in_scene, clean_up,
  disable_observations, make_manual, delete_automatic, dense_cloud_settings, scene_layer
};
struct TrackingSolveEditRequest final {
  TrackingSolveEditKind kind{TrackingSolveEditKind::solve_settings};
  std::string tracker;
  std::vector<std::string> tracks, targets;  // tracks: surfaces / landmarks; targets: shapes / artwork / the 3D Layer
  std::vector<std::int64_t> indices;         // masks
  std::int32_t frame{};                      // add_surface, key_surfaces
  std::vector<std::array<Point, 4>> corners;  // add_surface: one quad; key_surfaces: one per track
  std::optional<std::vector<Point>> region, exclusion;  // surface_settings (surface UV)
  std::optional<Point> position;             // place_in_scene on the ground (source px)
  std::vector<std::pair<std::string, PropertyValue>> values;
};

// `dense_cloud` starts the Dense Point Cloud job from the accepted solve (TrackingCommands::dense_point_cloud).
enum class TrackingCameraAction { track, solve, refine, dense_cloud };
struct TrackingCameraRequest final {
  std::string tracker;
  TrackingCameraAction action{TrackingCameraAction::track};
};
}  // namespace vecto::core
