#pragma once

#include "vecto/core/evaluator.hpp"
#include "vecto/core/perspective.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// Disposable editor service contract. Snap candidates are derived from an
// evaluated scene and never enter authoritative document state.
inline constexpr double kSnapToleranceLogicalPixels = 6.0;
inline constexpr double kTangentSnapToleranceLogicalPixels = 9.0;
inline constexpr double kDefaultGridSize = 24.0;
inline constexpr double kDefaultAngleIncrementDegrees = 15.0;

enum class SnapClass : std::uint8_t {
  guide,
  guide_intersection,
  layout_guide,
  layout_guide_intersection,
  curve_anchor,
  curve_midpoint,
  curve_extremum,
  curve_nearest,
  tangent,
  object_center,
  object_bound,
  equal_spacing,
  padding,
  text_baseline,
  joint,  // where Bones meet: a Bone's base or tip
  bone,   // along a Bone, between its joints
  artboard,
  grid,
  orthogonal_constraint,
  angle_constraint,
};

enum class AngleConstraint : std::uint8_t {
  none,
  configured,
  degrees_15,  // Compatibility alias for explicit legacy 15-degree tool gestures.
  degrees_90
};

enum class SnapAxis : std::uint8_t { horizontal, vertical };
enum class SnapResizeEdge : std::uint8_t { minimum, maximum };

enum SnapClassBits : std::uint32_t {
  snap_guides = 1U << 0U,
  snap_points = 1U << 1U,
  snap_curve_midpoints = 1U << 2U,
  snap_curves = 1U << 3U,
  snap_tangents = 1U << 4U,
  snap_object_centers = 1U << 5U,
  snap_object_bounds = 1U << 6U,
  snap_equal_spacing = 1U << 7U,
  snap_artboards = 1U << 8U,
  snap_grid = 1U << 9U,
  snap_text_baselines = 1U << 10U,
  snap_padding = 1U << 11U,
  snap_layout_guides = 1U << 12U,
  snap_joints = 1U << 13U,
  snap_bones = 1U << 14U,
  snap_all = 0x7fffU,
};

// Per-editor/workspace state. It is never document intent and is deliberately
// renderer/toolkit independent so every canvas gesture uses one preference set.
struct SnapPreferences final {
  bool enabled{true};
  bool curve_midpoints{true};
  bool curves{true};
  bool tangents{true};
  bool points{true};
  bool object_centers{true};
  bool orthogonal{true};
  bool angles{};
  double angle_increment_degrees{kDefaultAngleIncrementDegrees};
  bool grid{};
  double grid_size{kDefaultGridSize};
  bool show_grid{true};
  bool show_rulers{};
  bool show_layout_guides{};
  bool object_bounds{true};
  bool object_spacing{true};
  bool padding{true};
  bool layout_guides{true};
  bool text_baselines{true};
  bool joints{true};
  bool bones{true};
  friend bool operator==(const SnapPreferences&, const SnapPreferences&) = default;
};

[[nodiscard]] SnapPreferences normalized_snap_preferences(SnapPreferences value) noexcept;
[[nodiscard]] std::uint32_t enabled_snap_classes(const SnapPreferences& value) noexcept;
[[nodiscard]] double snapped_rotation_delta_degrees(
    double raw_delta_degrees, const SnapPreferences& preferences,
    bool control_held, bool shift_held) noexcept;
[[nodiscard]] Point orthogonal_delta_in_local_axes(
    Point raw_world_delta, AffineTransform object_to_world) noexcept;
[[nodiscard]] std::string_view snap_class_label(SnapClass value) noexcept;

struct Guide final {
  Uuid id;
  bool vertical{};
  double world_position{};
  friend bool operator==(const Guide&, const Guide&) = default;
};

struct SnapOverlayPrimitive final {
  enum class Kind : std::uint8_t { point, line, label, spacing_dimension }
      kind{Kind::point};
  Point first{};
  Point second{};
  std::string label;
  double measurement{};
  friend bool operator==(const SnapOverlayPrimitive&,
                         const SnapOverlayPrimitive&) = default;
};

struct SnapQuery final {
  Point moving_world{};
  std::optional<Point> gesture_origin_world;
  std::optional<Point> direction_world;
  // Constrain guide capture to a line through moving_world (edge resizing).
  std::optional<Point> guide_direction_world;
  std::optional<Rect> moving_bounds_world;
  std::optional<SnapAxis> equal_spacing_axis;
  std::optional<SnapResizeEdge> equal_spacing_resize_edge;
  std::vector<Uuid> excluded_sources;
  std::uint32_t enabled_classes{snap_all};
  AngleConstraint angle_constraint{AngleConstraint::none};
  double angle_increment_degrees{kDefaultAngleIncrementDegrees};
  double grid_size{kDefaultGridSize};
  // Logical view pixels per world unit and toolkit physical scale. Positional
  // capture follows the legacy six-logical-pixel contract.
  double world_to_view_scale{1.0};
  double toolkit_scale{1.0};
  // Explicit target conversion. A noninvertible target rejects the query.
  std::optional<AffineTransform> world_to_target_local{AffineTransform{}};
  // Plane units drive constraints and grid pitch; capture distances stay in view pixels.
  std::optional<ProjectiveTransform> plane_to_world;
  std::optional<Uuid> plane;
  std::optional<Rect> moving_bounds_plane;
};

enum class PerspectiveSnapRelation : std::uint8_t { none, same_plane, shared_spatial_point, visual_alignment };
struct SnapResult final {
  Point input_world{};
  Point snapped_world{};
  Point snapped_local{};
  SnapClass target_class{SnapClass::curve_anchor};
  std::optional<Uuid> source;
  double distance_view_pixels{};
  std::vector<Uuid> equal_spacing_sources;
  std::vector<SnapOverlayPrimitive> overlays;
  PerspectiveSnapRelation perspective_relation{PerspectiveSnapRelation::none};
  std::optional<std::array<double, 3>> spatial_point{};
};

class SnappingService final {
 public:
  void rebuild(const Document& document, const EvaluatedScene& scene,
               std::vector<Guide> guides = {});
  [[nodiscard]] std::optional<SnapResult> snap(const SnapQuery& query) const;
  [[nodiscard]] std::size_t candidate_count() const noexcept;

 private:
  [[nodiscard]] std::optional<SnapResult> snap_on_plane(const SnapQuery&) const;
  struct PointCandidate final {
    Point world{};
    SnapClass kind{SnapClass::curve_anchor};
    std::optional<Uuid> source;
    std::optional<Uuid> owner;
    std::size_t ordinal{};
  };
  struct CurveCandidate final {
    Point p0{};
    Point p1{};
    Point p2{};
    Point p3{};
    bool cubic{};
    Uuid owner;
    Uuid segment;
    std::size_t ordinal{};
  };
  struct DirectionCandidate final {
    Point world{};
    Point direction{};
    Uuid source;
    Uuid owner;
    std::size_t ordinal{};
  };
  struct BoundsCandidate final {
    Rect bounds{};
    Uuid owner;
  };
  // A shown (posed) Bone from its base to its tip.
  struct BoneCandidate final {
    Point base{};
    Point tip{};
    Uuid owner;
    std::size_t ordinal{};
  };
  [[nodiscard]] std::optional<SnapResult> snap_candidates(const SnapQuery&,
      const std::vector<BoundsCandidate>& bounds, const ProjectiveTransform* metric = nullptr) const;
  struct LayoutGuideCandidate final {
    std::array<Point, 4> corners;
    Uuid owner;
    std::vector<Uuid> ancestors;
  };

  std::vector<PointCandidate> points_;
  std::vector<CurveCandidate> curves_;
  std::vector<BoneCandidate> bones_;
  // Control-point bounds parallel to curves_, computed once per rebuild.
  struct CurveBounds final { double min_x{}, min_y{}, max_x{}, max_y{}; };
  std::vector<CurveBounds> curve_bounds_;
  std::vector<DirectionCandidate> directions_;
  std::vector<BoundsCandidate> bounds_;
  std::vector<BoundsCandidate> artboard_bounds_;
  std::vector<Guide> guides_;
  std::vector<LayoutGuideCandidate> layout_guides_;
  std::unordered_map<std::string, PerspectivePlaneMapping> planes_;
  std::unordered_map<std::string, Uuid> source_planes_;
  std::unordered_map<std::string, std::vector<BoundsCandidate>> plane_bounds_;
};

}  // namespace vecto::core
