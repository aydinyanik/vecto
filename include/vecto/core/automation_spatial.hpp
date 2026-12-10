#pragma once
// API-025 spatial (docs/slices/API-025-spatial.md): a side-effect free describe of explicit targets' or artboards'
// spatial objects (roles, authored poses in parent-local and artboard space, lens/light/catcher/3D Layer summaries,
// output cameras), creation of cameras, area lights, shadow catchers and perspective objects through API-006's
// creation flow, and one native solid/camera/catcher/environment/3D-move command per edit over explicit IDs.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/spatial.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kSceneTargets = 64, kSceneArtboards = 16, kSceneDescribedItems = 256;

struct SceneArtboardView final {
  std::string id, name;
  bool active{};
  std::optional<std::string> output_camera;  // empty: the implicit front camera
};
struct ScenePose final {
  SpatialPoint position, rotation, scale{1, 1, 1};
};
struct SceneCameraView final {
  bool orthographic{}, depth_of_field{};
  double focal_length{}, horizontal_aperture{}, vertical_aperture{}, orthographic_height{}, near_clip{}, far_clip{},
      focus_distance{}, f_stop{};
  // Bokeh (camera_intent.hpp): the iris 3D particles defocus with under Aperture bokeh.
  bool aperture_bokeh{};
  double aperture_blades{}, blade_curvature{}, aperture_rotation{}, aperture_aspect{};
};
struct SceneItemView final {
  std::string id, name, artboard;
  std::optional<std::string> parent;
  std::vector<std::string> roles;
  bool spatial{};
  ScenePose local;                         // authored base, parent space (px, degrees)
  std::optional<SpatialPoint> artboard_origin;  // the local origin in artboard 3D space (authored base)
  std::optional<SceneCameraView> camera;
  std::optional<std::array<double, 4>> light;   // power, width, height, spread
  bool light_scrim{};
  std::optional<std::array<double, 3>> catcher; // width, height, opacity
  bool catcher_transparent{};
  std::optional<std::string> environment, environment_image;  // 3D Layer
  double samples{};
  std::optional<std::string> perspective_mode, perspective_orientation;
  std::optional<std::string> solid_mode;
  double solid_depth{};
};
struct SceneDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<SceneArtboardView> artboards;
  std::vector<SceneItemView> items;
  bool truncated{};
  AutomationState state;
};

enum class SceneEditKind { make_3d, remove_3d, output_camera, place_catchers, environment_image, move, rotate, scale };
struct SceneEditRequest final {
  SceneEditKind kind{SceneEditKind::make_3d};
  std::vector<std::string> targets;          // make_3d, remove_3d, move; catchers; 3D Layers
  std::vector<std::string> around;           // place_catchers: 3D objects to surround (empty: the artboard's)
  std::optional<std::string> camera, artboard, image;  // output_camera; environment_image
  CatcherPlacement placement{CatcherPlacement::under};
  SpatialPoint delta;                        // move (artboard space, px)
  SpatialPoint axis{0, 0, 1};                // rotate: artboard-space axis (normalized)
  double degrees{};                          // rotate
  SpatialPoint factors{1, 1, 1};             // scale: along the artboard axes
  std::optional<SpatialPoint> pivot;         // rotate, scale (artboard space; default: first target's origin)
};
struct SceneEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
}  // namespace vecto::core
