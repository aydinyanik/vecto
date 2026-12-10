#include "point_distribution_handles.hpp"
#include "vecto/core/document_algorithms.hpp"

namespace vecto::ui::windows {

PointDistributionHandles point_distribution_handles(const core::PointGenerationIntent& value) {
  PointDistributionHandles result;
  if (value.cloner_distribution == core::ClonerDistribution::radial) {
    const double x=value.cloner_radial_radius,y=value.cloner_radial_radius_y;
    const auto radial=[&](double angle) {
      const double radians=(angle+value.cloner_radial_phase)*std::numbers::pi/180.0;
      return core::Point{x*std::cos(radians),y*std::sin(radians)};
    };
    result.local={{{x,-y},radial(value.cloner_radial_start_angle),
                   radial(value.cloner_radial_end_angle),{x,0},{0,-y}}};
    result.count=5;
    if (value.cloner_radial_pattern == core::ClonerRadialPattern::spiral) {
      result.local[2] = {x,0}; result.local[3] = {0,-y}; result.count=4;
    }
  } else if (value.cloner_distribution == core::ClonerDistribution::grid && value.cloner_area_shape == core::ClonerAreaShape::none) {
    const bool end=value.cloner_grid_spacing_mode==core::ClonerGridSpacingMode::end_point;
    const double x=value.cloner_grid_spacing.x*.5*(end?1:std::max(1u,value.cloner_grid_count_x)-1);
    const double y=value.cloner_grid_spacing.y*.5*(end?1:std::max(1u,value.cloner_grid_count_y)-1);
    result.local={{{-x,-y},{x,y},{x,-y}}}; result.count=3;
  } else if (value.cloner_distribution == core::ClonerDistribution::grid &&
             value.cloner_area_shape != core::ClonerAreaShape::reference) {
    const auto radius=value.cloner_area_radius;
    result.local={{{radius.x,-radius.y},{radius.x,0},{0,-radius.y}}}; result.count=3;
  }
  return result;
}

std::array<core::Point,5> point_distribution_world_handles(
    const core::PointGenerationIntent& value, const core::AffineTransform& world, double view_scale) {
  const auto layout=point_distribution_handles(value);
  std::array<core::Point,5> result{};
  const auto center=core::transform_point(world,{});
  for(std::size_t i=0;i<layout.count;++i) {
    result[i]=core::transform_point(world,layout.local[i]);
    if(value.cloner_distribution==core::ClonerDistribution::radial &&
       (i==1 || (i==2 && value.cloner_radial_pattern==core::ClonerRadialPattern::rings))) {
      // Screen-sized outward tiers keep start/end angles clear of the X size
      // control and each other, including a full 360-degree distribution.
      core::Point direction{result[i].x-center.x,result[i].y-center.y};
      double length=std::hypot(direction.x,direction.y);
      if(length<1e-9) {
        const double angle=((i==1?value.cloner_radial_start_angle:value.cloner_radial_end_angle)+
                            value.cloner_radial_phase)*std::numbers::pi/180.0;
        const auto unit=core::transform_point(world,{std::cos(angle),std::sin(angle)});
        direction={unit.x-center.x,unit.y-center.y}; length=std::hypot(direction.x,direction.y);
      }
      const double offset=28.0*i/std::max(1e-9,view_scale);
      if(length>1e-9) {result[i].x+=direction.x/length*offset; result[i].y+=direction.y/length*offset;}
    }
  }
  return result;
}

}  // namespace vecto::ui::windows
