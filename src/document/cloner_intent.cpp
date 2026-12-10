#include "vecto/core/document.hpp"
#include "vecto/core/cloner_intent.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/point_population.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {

bool valid_cloner_intent(const ClonerIntent& value) noexcept {
  if(!is_finite(value.cloner_value)||value.cloner_value<0||value.cloner_value>1||
     !is_finite(value.cloner_opacity)||value.cloner_opacity<0||value.cloner_opacity>1||!valid_color(value.cloner_color))return false;

  if (value.cloner_grid_count_x > kMaximumClonerCount ||
      value.cloner_grid_count_y > kMaximumClonerCount ||
      value.cloner_grid_count_z > kMaximumClonerCount ||
      value.cloner_radial_count > kMaximumClonerCount ||
      value.cloner_area_count > kMaximumClonerCount ||
      value.cloner_path_count > kMaximumClonerCount)
    return false;
  if (value.cloner_rows_count > kMaximumClonerCount ||
      (value.cloner_distribution == ClonerDistribution::radial && value.cloner_radial_pattern == ClonerRadialPattern::rings &&
       static_cast<std::uint64_t>(value.cloner_radial_count) * value.cloner_rows_count > kMaximumClonerCount) ||
      (value.cloner_distribution == ClonerDistribution::path &&
       static_cast<std::uint64_t>(value.cloner_path_count) * value.cloner_rows_count > kMaximumClonerCount) ||
      value.cloner_radial_pattern > ClonerRadialPattern::spiral || value.cloner_spiral_inner_radius < 0)
    return false;
  if (static_cast<std::uint64_t>(std::max(1u, value.cloner_grid_count_x)) *
          std::max(1u, value.cloner_grid_count_y) * std::max(1u, value.cloner_grid_count_z) >
      kMaximumClonerCount)
    return false;
  const std::array numbers{
      value.cloner_position.x, value.cloner_position.y, value.cloner_rotation,
      value.cloner_scale.x, value.cloner_scale.y,
      value.cloner_spatial.position_z, value.cloner_spatial.rotation_x,
      value.cloner_spatial.rotation_y, value.cloner_spatial.scale_z,
      value.cloner_grid_spacing_z,
      value.cloner_grid_x_step.spatial.position_z, value.cloner_grid_x_step.spatial.rotation_x,
      value.cloner_grid_x_step.spatial.rotation_y, value.cloner_grid_x_step.spatial.scale_z,
      value.cloner_grid_y_step.spatial.position_z, value.cloner_grid_y_step.spatial.rotation_x,
      value.cloner_grid_y_step.spatial.rotation_y, value.cloner_grid_y_step.spatial.scale_z,
      value.cloner_grid_z_step.position.x, value.cloner_grid_z_step.position.y,
      value.cloner_grid_z_step.spatial.position_z, value.cloner_grid_z_step.rotation,
      value.cloner_grid_z_step.spatial.rotation_x, value.cloner_grid_z_step.spatial.rotation_y,
      value.cloner_grid_z_step.scale.x, value.cloner_grid_z_step.scale.y,
      value.cloner_grid_z_step.spatial.scale_z,
#define VECTO_LAYOUT_NUMBER(ID, KEY, MEMBER, ...) value.MEMBER,
#define VECTO_LAYOUT_COUNT(...)
#define VECTO_LAYOUT_BOOL(...)
#define VECTO_LAYOUT_ENUM(...)
#include "vecto/core/point_layout_properties.inc"
#undef VECTO_LAYOUT_NUMBER
#undef VECTO_LAYOUT_COUNT
#undef VECTO_LAYOUT_BOOL
#undef VECTO_LAYOUT_ENUM
      value.cloner_grid_spacing.x, value.cloner_grid_spacing.y,
      value.cloner_grid_odd_row_x_offset, value.cloner_grid_even_row_x_offset,
      value.cloner_grid_odd_column_y_offset, value.cloner_grid_even_column_y_offset,
      value.cloner_grid_x_step.position.x, value.cloner_grid_x_step.position.y,
      value.cloner_grid_x_step.rotation, value.cloner_grid_x_step.scale.x,
      value.cloner_grid_x_step.scale.y, value.cloner_grid_y_step.position.x,
      value.cloner_grid_y_step.position.y, value.cloner_grid_y_step.rotation,
      value.cloner_grid_y_step.scale.x, value.cloner_grid_y_step.scale.y,
      value.cloner_radial_radius, value.cloner_radial_radius_y,
      value.cloner_radial_start_angle, value.cloner_radial_end_angle,
      value.cloner_radial_normal_offset, value.cloner_radial_phase,
      value.cloner_radial_angular_variation, value.cloner_area_radius.x,
      value.cloner_area_radius.y, value.cloner_area_inner_radius,
      value.cloner_area_spacing.x, value.cloner_area_spacing.y,
      value.cloner_area_odd_row_offset, value.cloner_area_even_row_offset,
      value.cloner_area_phase.x, value.cloner_area_phase.y,
      value.cloner_area_density,
      value.cloner_path_step, value.cloner_path_start, value.cloner_path_end,
      value.cloner_path_along_offset, value.cloner_path_normal_offset,
      value.cloner_path_speed, value.cloner_path_speed_variation,
      value.cloner_path_offset_variation, value.cloner_point_cloud_density};
  if (!std::ranges::all_of(numbers, [](double number) { return is_finite(number); }))
    return false;
  if (value.cloner_radial_radius < 0.0 || value.cloner_radial_radius_y < 0.0 ||
      value.cloner_area_radius.x < 0.0 || value.cloner_area_radius.y < 0.0 ||
      value.cloner_area_inner_radius < 0.0 || value.cloner_area_spacing.x <= 0.0 ||
      value.cloner_area_spacing.y <= 0.0 || value.cloner_area_density < 0.0 ||
      value.cloner_path_step <= 0.0 ||
      value.cloner_path_speed_variation < 0.0 ||
      value.cloner_path_start < 0.0 || value.cloner_path_start > 1.0 ||
      value.cloner_path_end < 0.0 || value.cloner_path_end > 1.0 ||
      value.cloner_point_cloud_density < 0.0 || value.cloner_point_cloud_density > 1.0)
    return false;
  if(value.cloner_area_placement>ClonerAreaPlacement::random)return false;
  const auto reference_valid = [](const std::optional<Uuid>& reference) {
    return !reference || is_uuid_v7(reference->text());
  };
  return reference_valid(value.cloner_area_reference) &&
      reference_valid(value.cloner_path_reference) &&
      reference_valid(value.cloner_point_cloud_reference) &&
      value.cloner_components.size() <= 64 && value.cloner_effectors.size() <= 16 &&
      std::ranges::all_of(value.cloner_components, [](const auto& resource) {
        if (!is_uuid_v7(resource.id.text()) || resource.name.empty() ||
            resource.topology_ids.size() > kMaximumClonerCount ||
            resource.member_ids.size() > kMaximumClonerCount ||
            resource.weights.size() > kMaximumClonerCount) return false;
        return std::ranges::all_of(resource.weights, [](const auto& weight) {
          return !weight.component_id.empty() && is_finite(weight.value) &&
              weight.value >= 0.0 && weight.value <= 1.0;
        });
      }) &&
      std::ranges::all_of(value.cloner_effectors, [&](const auto& assignment) {
        return is_uuid_v7(assignment.effector_id.text()) && is_finite(assignment.strength) &&
            std::abs(assignment.strength) <= 1.0 && reference_valid(assignment.selection_id) &&
            reference_valid(assignment.weight_map_id) &&
            assignment.member_anchor <= GeneratedMemberAnchor::baseline;
      });
}

}  // namespace vecto::core
