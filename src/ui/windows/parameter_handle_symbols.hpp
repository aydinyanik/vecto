#pragma once
#include "../../renderer/parameter_handle_symbols.hpp"
#include "pinch_viewport_handles.hpp"
#include <algorithm>
#include "vecto/core/document.hpp"
#include <array>
#include <cmath>

namespace vecto::ui::windows {
using HandleSymbol = renderer::ParameterHandleSymbol;
inline const core::PointGenerationIntent* point_distribution_intent(
    const core::Document& document, const core::Uuid& id) {
  if (const auto* generate = document.find_generate_modifier(id);
      generate && core::clones_child_sources(generate->kind)) return generate;
  return document.find_point_generator(id);
}
inline std::array<HandleSymbol,7> primitive_handle_symbols(core::PrimitiveKind kind) {
  using enum HandleSymbol;
  switch (kind) {
    case core::PrimitiveKind::rectangle: return {width,height,rounding};
    case core::PrimitiveKind::background:
    case core::PrimitiveKind::material:
    case core::PrimitiveKind::parametric_3d: return {};
    case core::PrimitiveKind::rose: return {radius,count,count,rotation};
    case core::PrimitiveKind::maurer_rose: return {radius,count,count,rotation};
    case core::PrimitiveKind::lissajous: return {width,height,count_x,count_y,rotation};
    case core::PrimitiveKind::hypocycloid: return {radius,count,count,rotation};
    case core::PrimitiveKind::fractal_curve: return {width,height,count,rounding};
    case core::PrimitiveKind::circle: return {width,height,size_xy};
    case core::PrimitiveKind::arc:
    case core::PrimitiveKind::pie: return {radius,rotation,rotation};
    // Canvas handle order differs from inspector field order for Star/Polygon.
    case core::PrimitiveKind::star: return {radius,radius,rounding,rounding,count};
    case core::PrimitiveKind::polygon: return {radius,rounding,count};
    case core::PrimitiveKind::donut: return {radius,radius};
    case core::PrimitiveKind::line: return {width};
    case core::PrimitiveKind::arrow: return {width,height,height,width,rounding};
    case core::PrimitiveKind::capsule: return {width,height,rounding};
    case core::PrimitiveKind::cross: return {width,height,axes_xy,rounding};
    case core::PrimitiveKind::spiral: return {radius,radius,rotation};
    case core::PrimitiveKind::gear: return {radius,radius,radius,rounding,count};
    case core::PrimitiveKind::trapezoid:
    case core::PrimitiveKind::parallelogram: return {width,height,width,rounding};
    case core::PrimitiveKind::speech_bubble: return {width,height,rounding,width,width,axes_xy};
    case core::PrimitiveKind::heart: return {width,height,height,rounding};
    case core::PrimitiveKind::cloud: return {width,height,count,width,rounding,count};
    case core::PrimitiveKind::crescent: return {radius,radius,width};
    case core::PrimitiveKind::teardrop: return {width,height,width,rounding};
    case core::PrimitiveKind::tetromino: return {size_xy,rounding};
    case core::PrimitiveKind::grid: return {spacing_x,spacing_y,count_x,count_y};
    case core::PrimitiveKind::pattern_grid: return {width,height,rotation};
    case core::PrimitiveKind::qr_code: return {size_xy};
    case core::PrimitiveKind::barcode: return {};
  }
  return {};
}
inline std::array<HandleSymbol,5> cloner_handle_symbols(const core::PointGenerationIntent& cloner) {
  using enum HandleSymbol;
  switch (cloner.cloner_distribution) {
    case core::ClonerDistribution::radial: return cloner.cloner_radial_pattern == core::ClonerRadialPattern::spiral
        ? std::array<HandleSymbol,5>{size_xy,rotation,width,height}
        : std::array<HandleSymbol,5>{size_xy,rotation,rotation,width,height};
    case core::ClonerDistribution::grid: return cloner.cloner_area_shape == core::ClonerAreaShape::none
        ? std::array<HandleSymbol,5>{axes_xy,axes_xy,axes_xy} : std::array<HandleSymbol,5>{size_xy,width,height};
    default: return {};
  }
}
inline HandleSymbol deformer_handle_symbol(const core::BendIntent& bend, std::size_t index) {
  using enum HandleSymbol;
  switch (bend.kind) {
    case core::DeformerKind::grid_warp: {
      const auto knots = std::min<std::size_t>(256,bend.grid_knots.size());
      return index < knots ? none : index < knots+2 ? width : height;
    }
    case core::DeformerKind::envelope:
    case core::DeformerKind::spirograph:
    case core::DeformerKind::stroke_width:
    case core::DeformerKind::grid_snap:
    case core::DeformerKind::inflate:
    case core::DeformerKind::angle_snap:
    case core::DeformerKind::julia:
    case core::DeformerKind::slice_extend:
    case core::DeformerKind::fit_curve:
    case core::DeformerKind::rig_binding: return none;
    case core::DeformerKind::bend:
    case core::DeformerKind::twist: return rotation;
    case core::DeformerKind::wave: return index == 0 ? height : spacing_x;
    case core::DeformerKind::bulge_pinch: return index == 0 ? axes_xy : index == 1 ? radius : rotation;
    case core::DeformerKind::circle_inversion: return index == 0 ? axes_xy : radius;
    case core::DeformerKind::mobius: return axes_xy;
    case core::DeformerKind::perspective: return index == 0 ? width : height;
    case core::DeformerKind::noise: return index == 0 ? axes_xy : spacing_x;
    case core::DeformerKind::spline:
    case core::DeformerKind::curl: return width;
    case core::DeformerKind::taper: return axes_xy;
  }
  return none;
}
} // namespace vecto::ui::windows
