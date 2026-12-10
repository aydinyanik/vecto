#include "generate_property_eligibility.hpp"
#include "vecto/core/generated_selection_outputs.hpp"
#include "vecto/core/speed_lines.hpp"

namespace vecto::core {

bool point_generation_layout_property_visible(const PointGenerationIntent& value, std::string_view id) noexcept {
  const bool bounded = value.cloner_area_shape != ClonerAreaShape::none;
  const bool spiral = value.cloner_radial_pattern == ClonerRadialPattern::spiral;
  if (id.starts_with("cloner.grid.")) return !bounded || id == kClonerGridWrapOffsets || id == kClonerGridOddColumnY || id == kClonerGridEvenColumnY;
  if (id.starts_with("cloner.radial.spiral.")) return spiral;
  if (id == kClonerRadialEndAngle || id == kClonerRadialAvoidDuplicate || id == kClonerRadialSingle) return !spiral;
  return true;
}

bool point_generation_property_eligible(const PointGenerationIntent& value, std::string_view property) noexcept {
  if (property.starts_with("cloner.")) {
    if (property == kClonerDistribution || property.starts_with("cloner.source.") ||
        property.starts_with("cloner.transform.") || property.starts_with("cloner.appearance."))
      return true;
    if (property.starts_with("cloner.rows."))
      return value.cloner_distribution == ClonerDistribution::path ||
          (value.cloner_distribution == ClonerDistribution::radial && value.cloner_radial_pattern == ClonerRadialPattern::rings);
    if (property.starts_with("cloner.grid."))
      return value.cloner_distribution == ClonerDistribution::grid;
    if (property.starts_with("cloner.radial."))
      return value.cloner_distribution == ClonerDistribution::radial;
    if (property.starts_with("cloner.area."))
      return value.cloner_distribution == ClonerDistribution::grid;
    if (property.starts_with("cloner.path."))
      return value.cloner_distribution == ClonerDistribution::path;
    return property.starts_with("cloner.point_cloud.") &&
        value.cloner_distribution == ClonerDistribution::point_cloud;
  }
  return false;
}

bool generate_property_eligible(const GenerateModifierIntent& value,
                                std::string_view property) noexcept {
  if (property.starts_with("automata.")) {
    if (value.kind != GenerateModifierKind::automata) return false;
    const auto rule = value.automata.rule;
    if (property == "automata.states") return rule == 2 || rule == 3 || rule == 4;
    if (property == "automata.threshold") return rule == 3 || rule == 4;
    return true;
  }
  if (property.starts_with("particle.")) return value.kind == GenerateModifierKind::particle_system;
  if (property.starts_with("trail.")) return value.kind == GenerateModifierKind::trail;
  if (property.starts_with("image_trace.")) return value.kind == GenerateModifierKind::image_trace;
  if (property.starts_with("repeat.")) return value.kind == GenerateModifierKind::repeat;
  // Linked scale reads Scale X for both axes; Scale Y keeps its authored value hidden.
  if (property == "transform_modifier.scale_y")
    return value.kind == GenerateModifierKind::transform && !value.transform_modifier.uniform_scale;
  if (property.starts_with("transform_modifier.")) return value.kind == GenerateModifierKind::transform;
  if (property == kGenerateDrawOrder) return generates_ordered_members(value.kind);
  if (property == kGenerateDrawOrderSeed)
    return generates_ordered_members(value.kind) && value.draw_order == GeneratedDrawOrder::random;
  if (property == "maze.solution_source") return value.kind == GenerateModifierKind::maze_solution;
  if (property.starts_with("maze.")) return value.kind == GenerateModifierKind::maze;
  if (property.starts_with("highlight.")) return value.kind == GenerateModifierKind::edge_highlight;
  if (property.starts_with("growth.")) return growth_property_eligible(value.kind, property);
  if (property.starts_with(kGeneratedOutputPrefix))
    return generated_selection_property_eligible(value, property);
  if (property.starts_with("packing.")) return value.kind == GenerateModifierKind::packing;
  if (property.starts_with("circle_packing.")) return value.kind == GenerateModifierKind::circle_packing;
  if (property.starts_with("puzzle.")) return value.kind == GenerateModifierKind::puzzle;
  if (property.starts_with("halftone.")) return value.kind == GenerateModifierKind::halftone;
  if (property.starts_with("speed_lines.")) return value.kind == GenerateModifierKind::speed_lines && !speed_lines_fx_only(property);
  if (property.starts_with("cross_cut.")) return value.kind == GenerateModifierKind::cross_cut;
  if (property.starts_with("vertex_bevel.")) return value.kind == GenerateModifierKind::vertex_bevel;
  if (property.starts_with("bezier_handles.")) return value.kind == GenerateModifierKind::bezier_handles;
  if (property == kKnifeOutlineCutEdges) return value.kind == GenerateModifierKind::knife;
  // Close Curve stays editable in every Connection mode (so the mode can be keyed);
  // the evaluator applies it to Pivots only and the inspector hides it elsewhere.
  if (property == kLoomSpline || property == kLoomClosed || property == kLoomConnection)
    return value.kind == GenerateModifierKind::point_loom;
  if (property == kGenerateKind || property == kNodeEnabled) return true;
  if(property.starts_with("cloner."))return clones_child_sources(value.kind) && point_generation_property_eligible(value,property);
  if (property == kGenerateLineJoin)
    return value.kind == GenerateModifierKind::path_offset ||
        value.kind == GenerateModifierKind::path_outline ||
        value.kind == GenerateModifierKind::flow_trails;
  if (property == kGenerateDistance)
    return value.kind == GenerateModifierKind::path_offset ||
        value.kind == GenerateModifierKind::sdf_blend ||
        value.kind == GenerateModifierKind::extrude;
  if (property == kOverlapTrimGap) return value.kind == GenerateModifierKind::overlap_trim;
  if (property == kOutlineMode || property == kOutlineAlignment ||
      property == kOutlineOffset || property == kOutlineWidth)
    return value.kind == GenerateModifierKind::path_outline;
  if (property == kOutlineSeparated)
    return value.kind == GenerateModifierKind::path_outline &&
        value.outline_mode == OutlineOutputMode::band;
  if (property == kGeneratePrimaryColor || property == kGenerateSecondaryColor ||
      property == kGenerateTertiaryColor)
    return false;
  if (property == kGenerateStrength)
    return value.kind == GenerateModifierKind::sdf_blend;
  if (property == kMorphProgress)
    return value.kind == GenerateModifierKind::morph;
  if (property == kExtrudeDirection || property == kExtrudeShowSides ||
      property == kExtrudeShowRear || property == kExtrudeProjection ||
      property == kExtrudeVanishingX || property == kExtrudeVanishingY ||
      property == kExtrudeFocalLength)
    return value.kind == GenerateModifierKind::extrude;
  if (property.starts_with("grid."))
    return value.kind == GenerateModifierKind::grid_split;
  // Tension shapes only Smooth curves.
  const auto smooth = [](const CurveInterpolationIntent& settings) {
    return settings.mode == CurveInterpolation::smooth;
  };
  if (property.starts_with("interpolate."))
    return value.kind == GenerateModifierKind::interpolate &&
        (property != kInterpolateTension || smooth(value.interpolate));
  if (property == kResampleInterpolation) return value.kind == GenerateModifierKind::resampler;
  if (property == kSubdivideInterpolation) return value.kind == GenerateModifierKind::subdivide;
  if (property == kSegmentizeInterpolation) return value.kind == GenerateModifierKind::segmentize;
  if (property == kResampleTension)
    return value.kind == GenerateModifierKind::resampler && smooth(value.interpolation);
  if (property == kSubdivideTension)
    return value.kind == GenerateModifierKind::subdivide && smooth(value.interpolation);
  if (property == kSegmentizeTension)
    return value.kind == GenerateModifierKind::segmentize && smooth(value.interpolation);
  if (property == kResampleMode || property == kResampleTolerance ||
      property == kResampleSpacing)
    return value.kind == GenerateModifierKind::resampler;
  if (property == kRoundingRadius || property == kRoundingSharedLimit)
    return value.kind == GenerateModifierKind::rounding;
  if (property.starts_with("trim.")) return value.kind == GenerateModifierKind::trim;
  if (property.starts_with("extend.")) return value.kind == GenerateModifierKind::extend_curve;
  if (property.starts_with("symmetry.")) return value.kind == GenerateModifierKind::symmetry;
  if (property.starts_with("subdivide.")) return value.kind == GenerateModifierKind::subdivide;
  if (property.starts_with("segmentize.")) return value.kind == GenerateModifierKind::segmentize;
  if (property.starts_with("weld.")) return value.kind == GenerateModifierKind::weld;
  if (property.starts_with("bridge.")) return value.kind == GenerateModifierKind::bridge;
  if (property.starts_with("close_gaps.")) return value.kind == GenerateModifierKind::close_gaps;
  if (property.starts_with("triangulate.")) return value.kind == GenerateModifierKind::triangulate;
  if (property.starts_with("delaunay.")) return value.kind == GenerateModifierKind::delaunay;
  if (property.starts_with("flow."))
    return value.kind == GenerateModifierKind::flow_trails;
  return property.starts_with("connect.") &&
      value.kind == GenerateModifierKind::connect_nearest;
}

}  // namespace vecto::core
