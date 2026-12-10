#pragma once
// API-011 paths over explicit owner-qualified IDs (docs/slices/API-011-paths.md): a describe of a
// Curve's contours and anchors, the Node/Pen tool's anchor commands, Convert/Merge/Split/Restore and
// the Shape Builder commit. 3D Splines (docs/features/splines-3d.md) are described and point-edited
// the same way, with Convert to 3D Spline, Flatten to Path and point moves in local 3D.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/core/spatial.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kPathTargets = 16, kPathAnchors = 64, kPathDescribedAnchors = 4096;

enum class PathSpace { local, world };

struct PathAnchorDescription final {
  PathAnchorIntent anchor;  // in the requested space; handles are absolute endpoints
  std::optional<Point> in, out;
  bool keyed{};
  // A 3D Spline only: local Z of the anchor and of its handle ends. Z is always in the spline's
  // own space, whatever space X and Y were requested in.
  std::optional<double> z, in_z, out_z;
};
struct PathContourDescription final {
  Uuid id;
  bool closed{};
  std::vector<Uuid> segments;
  std::vector<PathAnchorDescription> anchors;
};
struct PathDescription final {
  Uuid id;
  bool curve{}, even_odd{}, truncated{};
  bool spline_3d{};  // the curve is a 3D Spline; its anchors carry local Z
  AffineTransform world_matrix;
  std::vector<PathContourDescription> contours;
  std::size_t anchor_count{};
  std::vector<PathComponentRef> selected;  // its anchor selection when it is the primary object
};
struct PathDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<PathDescription> targets;
  AutomationState state;
};

struct PathRegionDescription final {
  std::size_t key{};
  Rect bounds;  // world
};
struct PathRegionsResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::uint64_t revision{};
  Uuid primary;
  std::vector<Uuid> sources;
  std::vector<PathRegionDescription> regions;
  AutomationState state;
};

struct PathAnchorSpec final {
  std::string contour, anchor;
};
struct PathMoveSpec final {
  std::string contour, anchor;
  PathComponent component{PathComponent::anchor};
  Point position;
};

// A point or handle end of a 3D Spline placed in the spline's local 3D space.
struct PathMove3DSpec final {
  std::string contour, anchor;
  PathComponent component{PathComponent::anchor};
  SpatialPoint position;
};

// The desktop adapter's kind tokens follow this order (src/ui/desktop/automation_paths.cpp).
enum class PathEditKind {
  move,
  node,
  insert,
  contour,
  select,
  key,
  convert,
  merge,
  split,
  restore,
  shape_builder,
  to_spline_3d,  // Convert to 3D Spline
  flatten,       // Flatten to Path
  move_3d,       // 3D Spline points in local 3D
};
struct PathEditRequest final {
  PathEditKind kind{PathEditKind::move};
  std::string owner;                       // move/node/insert/contour/select/key/move_3d
  PathSpace space{PathSpace::local};       // move
  bool break_handles{};                    // move
  std::vector<PathMoveSpec> moves;         // move
  std::vector<PathMove3DSpec> moves_3d;    // move_3d
  std::vector<PathAnchorSpec> anchors;     // node/select/key
  PathNodeAction action{PathNodeAction::sharp};  // node
  std::string contour, segment;            // insert/contour
  double parameter{0.5};                   // insert
  bool closed{true};                       // contour
  ComponentKeyCommand key{ComponentKeyCommand::set};  // key: set/clear_key/clear_track
  bool corner_channels{};                  // key: the Live Corner radius instead of the point channels
  // convert/merge/split/restore/to_spline_3d/flatten; Shape Builder sources
  std::vector<std::string> targets;
  bool glyphs{};                           // convert
  bool discard_depth{};                    // flatten: confirms dropping points off the plane and Z keys
  ShapeBuilderMode mode{ShapeBuilderMode::create};  // shape_builder
  std::vector<std::size_t> regions;        // shape_builder region keys (with revision)
  std::optional<std::uint64_t> revision;   // shape_builder plan revision
  std::vector<Point> points;               // shape_builder world points inside regions
};
struct PathEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> created, selection;    // insert: the new anchor; split/merge/Shape Builder: new nodes
  std::vector<PathComponentRef> components;  // the anchor selection after the call
  bool committed{}, history_recorded{};
  std::string label, message;
  AutomationState state;
};
}  // namespace vecto::core
