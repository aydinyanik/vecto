#pragma once

#include "document_primitives.hpp"
#include "effector_field_intent.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace vecto::core {

enum class ClonerDistribution : std::uint8_t { grid, radial, path, point_cloud };
enum class ClonerSourceMode : std::uint8_t { iterate, random };
enum class ClonerGridSpacingMode : std::uint8_t { per_step, end_point };
enum class ClonerGridAnchor : std::uint8_t {
  top_left, top, top_right, left, center, right, bottom_left, bottom, bottom_right
};
enum class ClonerRadialOrientation : std::uint8_t { fixed, radial, tangent };
enum class ClonerRadialPattern : std::uint8_t { rings, spiral };
enum class ClonerSingleCopyPosition : std::uint8_t { start, middle, end };
enum class ClonerAreaShape : std::uint8_t {
  rectangle, ellipse, circle, hexagon, triangle, triangle_inverted, donut, reference, none
};
enum class ClonerAreaPlacement : std::uint8_t { even, random };
enum class ClonerAreaAmount : std::uint8_t { count, density };
enum class ClonerPathRangeScope : std::uint8_t { per_contour, across_contours };
enum class ClonerPathMethod : std::uint8_t { count, even, step, points };
enum class ClonerPathOrientation : std::uint8_t { fixed, tangent };
enum class ClonerAppearanceScope : std::uint8_t { population, per_occurrence };
enum class ClonerViewportDisplay : std::uint8_t { automatic, full, bounds, points, off };

struct ClonerStepTransform final {
  Point position{};
  double rotation{};
  Point scale{1.0, 1.0};
  // Position Z, Rotation X/Y and Scale Z of the step; used only inside a 3D Layer.
  SpatialTransformIntent spatial{};
  friend bool operator==(const ClonerStepTransform&, const ClonerStepTransform&) = default;
};

// Complete Cloner settings retained from the legacy C:\Vecto contract. Every
// distribution remains authored while inactive; evaluated occurrences are not.
struct PointGenerationIntent {
  double cloner_value{1.0};
  double cloner_opacity{1.0};
  Color cloner_color{255,255,255,255};
  ClonerSourceMode cloner_source_mode{ClonerSourceMode::iterate};
  std::int32_t cloner_source_seed{};
  bool cloner_reset_coordinates{true};
  Point cloner_position{};
  double cloner_rotation{};
  Point cloner_scale{1.0, 1.0};
  // Position Z, Rotation X/Y and Scale Z of every clone. They place clones in depth
  // only inside a 3D Layer; flat artwork ignores them.
  SpatialTransformIntent cloner_spatial{};
  bool cloner_use_baseline{true};
  ClonerAppearanceScope cloner_appearance_scope{ClonerAppearanceScope::population};
  ClonerViewportDisplay cloner_viewport_display{ClonerViewportDisplay::automatic};
  bool cloner_show_indices{};
  bool cloner_show_reference{};
  std::vector<ComponentResourceIntent> cloner_components;
  std::vector<EffectorAssignment> cloner_effectors;

  ClonerDistribution cloner_distribution{ClonerDistribution::grid};
#define VECTO_LAYOUT_NUMBER(ID, KEY, MEMBER, LABEL, DEFAULT) double MEMBER{DEFAULT};
#define VECTO_LAYOUT_COUNT(ID, KEY, MEMBER, LABEL, DEFAULT) std::uint32_t MEMBER{DEFAULT};
#define VECTO_LAYOUT_BOOL(ID, KEY, MEMBER, LABEL, DEFAULT) bool MEMBER{DEFAULT};
#define VECTO_LAYOUT_ENUM(ID, KEY, MEMBER, LABEL, TYPE, DEFAULT, MAX) TYPE MEMBER{TYPE::DEFAULT};
#include "point_layout_properties.inc"
#undef VECTO_LAYOUT_NUMBER
#undef VECTO_LAYOUT_COUNT
#undef VECTO_LAYOUT_BOOL
#undef VECTO_LAYOUT_ENUM

  std::uint32_t cloner_grid_count_x{5};
  std::uint32_t cloner_grid_count_y{};
  // Layers stacked along Z; one layer keeps a flat grid.
  std::uint32_t cloner_grid_count_z{1};
  ClonerGridSpacingMode cloner_grid_spacing_mode{ClonerGridSpacingMode::per_step};
  Point cloner_grid_spacing{50.0, 50.0};
  double cloner_grid_spacing_z{50.0};
  bool cloner_grid_wrap_offsets{};
  double cloner_grid_odd_row_x_offset{};
  double cloner_grid_even_row_x_offset{};
  double cloner_grid_odd_column_y_offset{};
  double cloner_grid_even_column_y_offset{};
  ClonerStepTransform cloner_grid_x_step{};
  ClonerStepTransform cloner_grid_y_step{};
  ClonerStepTransform cloner_grid_z_step{};
  ClonerGridAnchor cloner_grid_anchor{ClonerGridAnchor::center};

  std::uint32_t cloner_radial_count{8};
  double cloner_radial_radius{100.0};
  double cloner_radial_radius_y{100.0};
  bool cloner_radial_linked_radii{true};
  double cloner_radial_start_angle{};
  double cloner_radial_end_angle{360.0};
  ClonerRadialOrientation cloner_radial_orientation{ClonerRadialOrientation::fixed};
  bool cloner_radial_flip_direction{true};
  double cloner_radial_normal_offset{};
  double cloner_radial_phase{};
  double cloner_radial_angular_variation{};
  std::int32_t cloner_radial_seed{};
  ClonerSingleCopyPosition cloner_radial_single_copy{ClonerSingleCopyPosition::middle};
  bool cloner_radial_align{}; // schema-21 compatibility alias for radial orientation

  ClonerAreaShape cloner_area_shape{ClonerAreaShape::none};
  std::optional<Uuid> cloner_area_reference;
  bool cloner_area_linked_radii{true};
  Point cloner_area_radius{100.0, 100.0};
  double cloner_area_inner_radius{};
  ClonerAreaPlacement cloner_area_placement{ClonerAreaPlacement::even};
  Point cloner_area_spacing{50.0, 50.0};
  double cloner_area_odd_row_offset{};
  double cloner_area_even_row_offset{};
  Point cloner_area_phase{};
  ClonerAreaAmount cloner_area_amount{ClonerAreaAmount::count};
  std::uint32_t cloner_area_count{5};
  double cloner_area_density{1.0};
  std::int32_t cloner_area_seed{};

  std::optional<Uuid> cloner_path_reference;
  std::int32_t cloner_path_contour{-1}; // -1 means all
  ClonerPathRangeScope cloner_path_range_scope{ClonerPathRangeScope::per_contour};
  ClonerPathMethod cloner_path_method{ClonerPathMethod::even};
  std::uint32_t cloner_path_count{5};
  double cloner_path_step{50.0};
  bool cloner_path_per_segment{};
  double cloner_path_start{};
  double cloner_path_end{1.0};
  double cloner_path_along_offset{};
  // Cloner-local distance per timeline second; variation is a seeded +/- amount.
  double cloner_path_speed{};
  double cloner_path_speed_variation{};
  double cloner_path_normal_offset{};
  bool cloner_path_loop{};
  ClonerPathOrientation cloner_path_orientation{ClonerPathOrientation::fixed};
  bool cloner_path_reverse{};
  double cloner_path_offset_variation{};
  std::int32_t cloner_path_seed{};
  ClonerSingleCopyPosition cloner_path_single_copy{ClonerSingleCopyPosition::middle};

  std::optional<Uuid> cloner_point_cloud_reference;
  double cloner_point_cloud_density{1.0};
  std::int32_t cloner_point_cloud_seed{};
  bool cloner_point_cloud_use_rotation{};

  friend bool operator==(const PointGenerationIntent&, const PointGenerationIntent&) = default;
};

using ClonerIntent = PointGenerationIntent;

[[nodiscard]] inline std::optional<Uuid> point_generation_reference(const PointGenerationIntent& p) {
  if(p.cloner_distribution==ClonerDistribution::grid && p.cloner_area_shape==ClonerAreaShape::reference)return p.cloner_area_reference;
  if(p.cloner_distribution==ClonerDistribution::path)return p.cloner_path_reference;
  if(p.cloner_distribution==ClonerDistribution::point_cloud)return p.cloner_point_cloud_reference;
  return {};
}

[[nodiscard]] bool valid_cloner_intent(const ClonerIntent& value) noexcept;

}  // namespace vecto::core
