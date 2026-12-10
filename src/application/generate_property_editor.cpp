#include "generate_property_editor.hpp"
#include "cloner_property_editor.hpp"
#include "procedural_animation_edit.hpp"
#include "vecto/core/procedural_animation.hpp"
#include "vecto/core/generated_selection_outputs.hpp"
#include "vecto/core/particle_components.hpp"
#include "vecto/core/particle_references.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/object_field_settings.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace vecto::core {
namespace {

ActionResult success() { return {true, {}}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

double edited(double current, double value, PropertyEditMode mode) {
  if (mode == PropertyEditMode::add) return current + value;
  if (mode == PropertyEditMode::multiply) return current * value;
  return value;
}

bool curve_interpolation_property(std::string_view id) {
  return id == kInterpolateMode || id == kInterpolateTension || id == kInterpolateStrength ||
      id == kResampleInterpolation || id == kResampleTension || id == kSubdivideInterpolation ||
      id == kSubdivideTension || id == kSegmentizeInterpolation || id == kSegmentizeTension;
}

bool transform_property(std::string_view id) {
  return id == kTransformPositionX || id == kTransformPositionY ||
      id == kTransformRotation || id == kTransformScaleX ||
      id == kTransformScaleY || id == kTransformOriginX ||
      id == kTransformOriginY;
}

}  // namespace

ActionResult apply_generate_property_edit(GenerateModifierIntent& generate,
                                          const PropertyEdit& edit) {
  if (edit.id.starts_with("automata.")) {
    if (generate.kind != GenerateModifierKind::automata) return failure("Select an Automata generator");
    for (const auto& spec : kAutomataNumbers) {
      if (spec.id != edit.id) continue;
      double value{};
      if (const auto* number = std::get_if<double>(&edit.value))
        value = edited(generate.automata.*spec.member, *number, edit.mode);
      else if (const auto* text = std::get_if<std::string>(&edit.value)) {
        if (edit.id != "automata.rule" && edit.id != "automata.neighborhood" && edit.id != "automata.boundary")
          return failure("Automata parameter requires a number");
        const std::span<const std::string_view> choices = edit.id == "automata.rule" ? kAutomataRules
            : edit.id == "automata.neighborhood" ? std::span<const std::string_view>{kAutomataNeighborhoods}
            : std::span<const std::string_view>{kAutomataBoundaries};
        const auto found = std::ranges::find(choices, *text);
        if (found == choices.end()) return failure("Invalid Automata choice");
        value = static_cast<double>(found - choices.begin());
      } else return failure("Invalid Automata value");
      if (!std::isfinite(value)) return failure("Invalid Automata value");
      value = std::clamp(value, spec.minimum, spec.maximum);
      generate.automata.*spec.member = spec.discrete ? std::round(value) : value;
      return success();
    }
    return failure("Unknown Automata parameter");
  }
#include "particle_property_edit.inc"
#include "trail_property_edit.inc"
#include "image_trace_property_edit.inc"
  if (edit.id == kGenerateDrawOrder || edit.id == kGenerateDrawOrderSeed) {
    if (!generates_ordered_members(generate.kind)) return failure("This generator has no Draw Order");
    const auto current = procedural_animation_base(generate, edit.id);
    const auto next = current ? edited_procedural_animation_value(*current, edit) : std::nullopt;
    if (!next || !apply_procedural_animation_value(generate, edit.id, *next)) return failure("Invalid Draw Order");
    return success();
  }
  if (edit.id.starts_with("puzzle.")) {
    if (generate.kind != GenerateModifierKind::puzzle) return failure("Ineligible Puzzle parameter");
    auto* reference = edit.id == kPuzzleOutlineShape ? &generate.puzzle.outline_shape
        : edit.id == kPuzzleCutLines ? &generate.puzzle.cut_lines
        : edit.id == kPuzzleTabProfile ? &generate.puzzle.tab_profile : nullptr;
    if (reference) {
      const auto* value = std::get_if<std::string>(&edit.value);
      if (!value || (!value->empty() && !is_uuid_v7(*value))) return failure("Invalid Puzzle reference");
      *reference = value->empty() ? std::nullopt : std::optional{Uuid{*value}};
      return success();
    }
    const auto current = procedural_animation_base(generate, edit.id);
    if (!current) return failure("Puzzle has no " + edit.id + " parameter");
    const auto next = edited_procedural_animation_value(*current, edit);
    if (!next || !apply_procedural_animation_value(generate, edit.id, *next))
      return failure("Puzzle value is invalid or out of range");
    return success();
  }
  if (edit.id.starts_with("repeat.")) {
    if (generate.kind != GenerateModifierKind::repeat) return failure("Ineligible Repeat parameter");
    const auto current = procedural_animation_base(generate, edit.id);
    const auto next = current ? edited_procedural_animation_value(*current, edit) : std::nullopt;
    if (!next || !apply_procedural_animation_value(generate, edit.id, *next)) return failure("Invalid Repeat value");
    return success();
  }
  if (edit.id.starts_with("transform_modifier.")) {
    if (generate.kind != GenerateModifierKind::transform) return failure("Ineligible Transform parameter");
    const auto current = procedural_animation_base(generate, edit.id);
    const auto next = current ? edited_procedural_animation_value(*current, edit) : std::nullopt;
    if (!next || !apply_procedural_animation_value(generate, edit.id, *next)) return failure("Invalid Transform value");
    return success();
  }
  if (curve_interpolation_property(edit.id)) {
    const auto current = procedural_animation_base(generate, edit.id);
    if (!current) return failure("This modifier has no " + edit.id + " parameter");
    const auto next = edited_procedural_animation_value(*current, edit);
    if (!next || !apply_procedural_animation_value(generate, edit.id, *next))
      return failure("Invalid interpolation value");
    return success();
  }
  // Bezier Handles validates through its typed parameter table (generate_animation_properties.inc).
  if (edit.id.starts_with("bezier_handles.")) {
    if (generate.kind != GenerateModifierKind::bezier_handles) return failure("Ineligible Bezier Handles parameter");
    const auto current = procedural_animation_base(generate, edit.id);
    if (!current) return failure("Bezier Handles has no " + edit.id + " parameter");
    const auto next = edited_procedural_animation_value(*current, edit);
    if (!next || !apply_procedural_animation_value(generate, edit.id, *next))
      return failure("Bezier Handles value is invalid or out of range");
    return success();
  }
  if (edit.id.starts_with("vertex_bevel.")) {
    if (generate.kind != GenerateModifierKind::vertex_bevel) return failure("Ineligible Vertex Bevel parameter");
    if (edit.id == kVertexBevelStyle) {
      const auto* name = std::get_if<std::string>(&edit.value);
      const auto style = name ? parse_vertex_bevel_style(*name) : std::nullopt;
      if (!style) return failure("Invalid Vertex Bevel style");
      generate.vertex_bevel.style = *style;
      return success();
    }
    auto& bevel = generate.vertex_bevel;
    double* target = edit.id == kVertexBevelRadius ? &bevel.radius :
        edit.id == kVertexBevelMinimumAngle ? &bevel.minimum_angle :
        edit.id == kVertexBevelMaximumAngle ? &bevel.maximum_angle :
        edit.id == kVertexBevelPatchBias ? &bevel.patch_bias : nullptr;
    const auto* number = std::get_if<double>(&edit.value);
    if (!target || !number || !is_finite(*number)) return failure("Vertex Bevel requires a finite number");
    const auto next = edited(*target, *number, edit.mode);
    const double low = edit.id == kVertexBevelPatchBias ? -1.0 : 0.0;
    const double high = edit.id == kVertexBevelRadius ? 1e6 : edit.id == kVertexBevelPatchBias ? 1.0 : 180.0;
    if (!is_finite(next) || next < low || next > high) return failure("Vertex Bevel value is out of range");
    *target = next;
    return success();
  }
  if (edit.id.starts_with("maze.")) {
    if (edit.id == "maze.cutters" || edit.id == "maze.solution_source") {
      const auto* value = std::get_if<std::string>(&edit.value);
      if (!value || (!value->empty() && !is_uuid_v7(*value)) ||
          generate.kind != (edit.id == "maze.cutters" ? GenerateModifierKind::maze : GenerateModifierKind::maze_solution))
        return failure("Invalid Maze reference");
      (edit.id == "maze.cutters" ? generate.maze.cutters : generate.maze.solution_source) = value->empty() ? std::nullopt : std::optional{Uuid{*value}};
      return success();
    }
    if (generate.kind != GenerateModifierKind::maze) return failure("Ineligible Maze parameter");
    if (edit.id == "maze.cut_mode") {
      const auto* name = std::get_if<std::string>(&edit.value);
      const auto value = name ? parse_maze_cut_mode(*name) : std::nullopt;
      if (!value) return failure("Invalid Maze cutter mode");
      generate.maze.cut_mode = *value; return success();
    }
    if (edit.id == "maze.layout") {
      const auto* name = std::get_if<std::string>(&edit.value);
      const auto value = name ? parse_maze_layout(*name) : std::nullopt;
      if (!value) return failure("Invalid Maze layout");
      generate.maze.layout = *value; return success();
    }
    if (edit.id == "maze.algorithm") {
      const auto* name = std::get_if<std::string>(&edit.value);
      const auto value = name ? parse_maze_algorithm(*name) : std::nullopt;
      if (!value) return failure("Invalid Maze algorithm");
      generate.maze.algorithm = *value; return success();
    }
    if (edit.id == "maze.automatic_openings" || edit.id == "maze.show_solution") {
      const auto* value = std::get_if<bool>(&edit.value);
      if (!value) return failure("Maze option requires a Boolean");
      (edit.id == "maze.automatic_openings" ? generate.maze.automatic_openings : generate.maze.show_solution) = *value;
      return success();
    }
#define VECTO_MAZE_NUMBER(M, L, LOW, HIGH, D, I) \
    if (edit.id == "maze." #M) { \
      const auto* number = std::get_if<double>(&edit.value); \
      if (!number || !is_finite(*number)) return failure("Maze requires a finite number"); \
      const double next = edited(generate.maze.M, *number, edit.mode); \
      if (!is_finite(next) || next < LOW || next > HIGH || (I && std::floor(next) != next)) return failure("Maze value is out of range"); \
      generate.maze.M = static_cast<decltype(generate.maze.M)>(next); return success(); \
    }
#include "vecto/core/maze_numbers.inc"
#undef VECTO_MAZE_NUMBER
    return failure("Unknown Maze parameter");
  }
  if (edit.id.starts_with("highlight.")) {
    const auto* value = std::get_if<double>(&edit.value);
    if (generate.kind != GenerateModifierKind::edge_highlight || !value || !is_finite(*value))
      return failure("Edge Highlight requires an eligible finite number");
    bool valid = false;
    visit_highlight_number(generate.highlight, edit.id, [&](double& number, double low, double high) {
      const double next = edited(number, *value, edit.mode);
      valid = is_finite(next) && next >= low && next <= high;
      if (valid) number = next;
    });
    return valid ? success() : failure("Edge Highlight value is out of range");
  }
  if (edit.id.starts_with("cross_cut.")) {
    if (generate.kind != GenerateModifierKind::cross_cut) return failure("Ineligible Cross Cut parameter");
    if (edit.id == kCrossCutGapSize) {
      const auto* value = std::get_if<double>(&edit.value);
      if (!value || !is_finite(*value)) return failure("Gap Size requires a finite number");
      const double next = edited(generate.cross_cut.gap_size, *value, edit.mode);
      if (!is_finite(next) || next < 0.0 || next > 1e6) return failure("Gap Size is out of range");
      generate.cross_cut.gap_size = next;
    } else {
      const auto* value = std::get_if<bool>(&edit.value);
      if (!value) return failure("Cross Cut option requires a Boolean");
      if (edit.id == kCrossCutReverseObjects) generate.cross_cut.reverse_objects = *value;
      else if (edit.id == kCrossCutReversePath) generate.cross_cut.reverse_path = *value;
      else if (edit.id == kCrossCutTrimByGap) generate.cross_cut.trim_by_gap = *value;
      else return failure("Unknown Cross Cut parameter");
    }
    return success();
  }
  if (edit.id.starts_with("growth.")) {
    if (!growth_property_eligible(generate.kind, edit.id)) return failure("Ineligible growth parameter");
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) \
    if (edit.id == "growth." #M) { \
      const auto* number = std::get_if<double>(&edit.value); \
      if (!number || !is_finite(*number)) return failure("Growth requires a finite number"); \
      const auto next = edited(generate.growth.M, *number, edit.mode); \
      if (!is_finite(next) || next < LOW || next > HIGH || (I && std::floor(next) != next)) return failure("Growth value is out of range"); \
      generate.growth.M = next; return success(); \
    }
#define VECTO_GROWTH_BOOL(M, L, S, D, K) \
    if (edit.id == "growth." #M) { const auto* v = std::get_if<bool>(&edit.value); \
      if (!v) { return failure("Growth requires a Boolean"); } generate.growth.M = *v; return success(); }
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
    return failure("Unknown growth parameter");
  }
  if (edit.id == kLoomConnection) {
    const auto* value = std::get_if<std::string>(&edit.value);
    const auto mode = value ? parse_loom_connection(*value) : std::nullopt;
    if (!mode || generate.kind != GenerateModifierKind::point_loom)
      return failure("Invalid Point Loom connection mode");
    generate.loom_connection = *mode;
    return success();
  }
  if (edit.id == kLoomSpline) {
    const auto* value = std::get_if<std::string>(&edit.value);
    const auto mode = value ? parse_blend_spline(*value) : std::nullopt;
    if (!mode || generate.kind != GenerateModifierKind::point_loom)
      return failure("Invalid Point Loom spline mode");
    generate.loom_spline = *mode;
    return success();
  }
  if (edit.id.starts_with(kGeneratedOutputPrefix)) {
    const auto* value = std::get_if<bool>(&edit.value);
    auto* target = generated_selection_value(generate.selection_outputs, edit.id);
    if (!value || !target || !generated_selection_property_eligible(generate, edit.id))
      return failure("Invalid generated selection output");
    *target = *value;
    return success();
  }
  if (transform_property(edit.id)) {
    const auto* value = std::get_if<double>(&edit.value);
    if (!value || !is_finite(*value)) return failure("transform requires a finite number");
    double* target = edit.id == kTransformPositionX ? &generate.transform.position.x :
        edit.id == kTransformPositionY ? &generate.transform.position.y :
        edit.id == kTransformRotation ? &generate.transform.rotation :
        edit.id == kTransformScaleX ? &generate.transform.scale.x :
        edit.id == kTransformScaleY ? &generate.transform.scale.y :
        edit.id == kTransformOriginX ? &generate.transform.origin.x :
        &generate.transform.origin.y;
    *target = edited(*target, *value, edit.mode);
    generate.transform.affine.reset();
    return is_finite(*target) ? success() : failure("relative transform overflowed");
  }
#include "halftone_property_edit.inc"
  if (edit.id.starts_with("speed_lines.")) {
    auto& intent = generate.speed_lines;
    auto& s = intent.lines;
    if (edit.id == "speed_lines.layout" || edit.id == "speed_lines.style" || edit.id == "speed_lines.grow_from") {
      const auto* text = std::get_if<std::string>(&edit.value);
      if (!text) return failure("Speed Lines choice requires a name");
      if (edit.id == "speed_lines.layout") {
        const auto choice = parse_speed_lines_enum<SpeedLinesLayout>(*text);
        if (!choice) return failure("Invalid Speed Lines layout");
        s.layout = *choice;
      } else if (edit.id == "speed_lines.style") {
        const auto choice = parse_speed_lines_enum<SpeedLinesStyle>(*text);
        if (!choice) return failure("Invalid Speed Lines style");
        s.style = *choice;
      } else {
        const auto choice = parse_speed_lines_enum<SpeedLinesGrowFrom>(*text);
        if (!choice) return failure("Invalid Speed Lines Grow From");
        s.grow_from = *choice;
      }
      return success();
    }
    for (const auto& slot : speed_lines_color_slots()) if (edit.id == slot.id) {
      const auto* value = std::get_if<Color>(&edit.value);
      if (!value || !valid_color(*value)) return failure("Invalid Speed Lines color");
      s.*slot.member = *value;
      return success();
    }
    const auto* value = std::get_if<double>(&edit.value);
    if (!value || !std::isfinite(*value)) return failure("Speed Lines value requires a finite number");
    bool valid = false;
    visit_speed_lines_number(intent, edit.id, [&](auto& target, double low, double high, bool integral) {
      using Number = std::remove_cvref_t<decltype(target)>;
      const auto next = edited(double(target), *value, edit.mode);
      valid = std::isfinite(next) && next >= low && next <= high && (!integral || std::floor(next) == next);
      if (valid) target = static_cast<Number>(next);
    });
    if (!valid) return failure("Speed Lines value is out of range");
    return success();
  }
#include "circle_packing_property_edit.inc"
  if (edit.id.starts_with("packing.")) {
    auto& p = generate.packing;
    if (edit.id == "packing.fixed_layout") {
      const auto* v = std::get_if<bool>(&edit.value);
      if (!v) return failure("Fixed Layout requires a boolean");
      p.fixed_layout = *v;
    } else if (edit.id == "packing.scale_field" || edit.id == "packing.mask_field") {
      const auto* v = std::get_if<std::string>(&edit.value);
      if (!v || (!v->empty() && !is_uuid_v7(*v))) return failure("Invalid Field reference");
      const std::string target=edit.id=="packing.scale_field"?"packing.scale":"packing.mask";
      const std::string other=edit.id=="packing.scale_field"?"packing.mask":"packing.scale";
      std::erase_if(generate.field_assignments,[&](auto& assignment) {
        if(std::ranges::find(assignment.target_properties,"*")!=assignment.target_properties.end()) {
          assignment.target_properties={other};return false;
        }
        const bool removed=std::erase(assignment.target_properties,target)>0;
        return removed && assignment.target_properties.empty();
      });
      p.scale_field.reset();p.mask_field.reset();
      if(!v->empty())generate.field_assignments.push_back({Uuid{*v},FieldBlendMode::multiply,1.0,{target}});
    } else {
      const auto* v = std::get_if<double>(&edit.value);
      if (!v || !is_finite(*v)) return failure("Packing requires a finite number");
      bool found = false;
#define VECTO_PACK_NUMBER(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) \
      if (edit.id == "packing." ID) { p.MEMBER = edited(p.MEMBER, *v, edit.mode); found = true; }
#include "vecto/core/packing_properties.inc"
#undef VECTO_PACK_NUMBER
      if (!found) return failure("Unknown Packing property");
    }
    return valid_packing_intent(p) ? success() : failure("Packing value is out of range");
  }
  if (edit.id.starts_with("cloner."))
    return apply_cloner_property_edit(generate, edit);
  if (edit.id == "trim.units") {
    const auto* text = std::get_if<std::string>(&edit.value);
    const auto units = text ? trim_units_from_name(*text) : std::nullopt;
    if (!units) return failure("Invalid Trim units");
    generate.trim.units = *units; return success();
  }
  if (edit.id == "trim.reverse" || edit.id == kTrimConnectedNetwork) {
    const auto* value = std::get_if<bool>(&edit.value);
    if (!value) return failure("Trim option requires a boolean");
    (edit.id == "trim.reverse" ? generate.trim.reverse : generate.trim.connected_network) = *value;
    return success();
  }
  bool valid_trim_number = true;
  if (visit_trim_number(generate.trim, edit.id, [&](auto& target, double low, double high) {
    const auto* value = std::get_if<double>(&edit.value);
    const double next = value ? edited(target, *value, edit.mode) : std::numeric_limits<double>::quiet_NaN();
    using Number = std::remove_cvref_t<decltype(target)>;
    valid_trim_number = std::isfinite(next) && next >= low && next <= high &&
        (!std::is_integral_v<Number> || std::floor(next) == next);
    if (valid_trim_number) target = static_cast<Number>(next);
  })) return valid_trim_number ? success() : failure("Trim value is out of range");
  if (edit.id == kNodeEnabled || edit.id == kLoomClosed || edit.id == kKnifeOutlineCutEdges || edit.id == kOutlineSeparated ||
      edit.id == kExtrudeShowSides || edit.id == kExtrudeShowRear ||
      edit.id == kRoundingSharedLimit || edit.id == kSymmetryTrimOverlap ||
      edit.id == kCloseGapsSmooth || edit.id == kClonerRadialAlign || edit.id == kFlowNoiseEnabled ||
      edit.id == kExtendStart || edit.id == kExtendEnd || edit.id == kExtendStabilize) {
    const auto* value = std::get_if<bool>(&edit.value);
    if (!value) return failure(edit.id + " requires a Boolean value");
    if (edit.id == kNodeEnabled) generate.enabled = *value;
    else if (edit.id == kLoomClosed) generate.loom_closed = *value;
    else if (edit.id == kKnifeOutlineCutEdges) generate.knife_outline_cut_edges = *value;
    else if (edit.id == kOutlineSeparated) generate.separated = *value;
    else if (edit.id == kExtrudeShowSides) generate.extrude_show_sides = *value;
    else if (edit.id == kExtrudeShowRear) generate.extrude_show_rear = *value;
    else if (edit.id == kRoundingSharedLimit) generate.shared_limit = *value;
    else if (edit.id == kSymmetryTrimOverlap) generate.symmetry_trim_overlap = *value;
    else if (edit.id == kCloseGapsSmooth) generate.close_gap_smooth = *value;
    else if (edit.id == kFlowNoiseEnabled) generate.trail_noise_enabled = *value;
    else if (edit.id == kExtendStart) generate.extend_start = *value;
    else if (edit.id == kExtendEnd) generate.extend_end = *value;
    else if (edit.id == kExtendStabilize) generate.extend_stabilize = *value;
    else generate.cloner_radial_align = *value;
    return success();
  }
  if (edit.id == kNodeVisibility) {
    const auto* value = std::get_if<Visibility>(&edit.value);
    if (!value) return failure("visibility requires a tri-state value");
    generate.visibility = *value;
    return success();
  }
  if (edit.id == kGeneratePrimaryColor || edit.id == kGenerateSecondaryColor ||
      edit.id == kGenerateTertiaryColor) {
    const auto* value = std::get_if<Color>(&edit.value);
    if (!value) return failure("generated role color requires a color value");
    (edit.id == kGeneratePrimaryColor ? generate.primary_fill :
     edit.id == kGenerateSecondaryColor ? generate.secondary_fill :
                                          generate.tertiary_fill).color = *value;
    return success();
  }
  if (edit.id == kGenerateKind || edit.id == kGenerateLineJoin ||
      edit.id == kOutlineMode || edit.id == kOutlineAlignment ||
      edit.id == kExtrudeProjection || edit.id == kResampleMode ||
      edit.id == kTrimDistribution || edit.id == kSymmetryPattern ||
      edit.id == kFlowAlignment || edit.id == kClonerDistribution ||
      edit.id == kExtendMode || edit.id == kGridPattern || edit.id == kGridOutput || edit.id == kGridFit) {
    const auto* value = std::get_if<std::string>(&edit.value);
    if (!value) return failure(edit.id + " requires a text enum value");
    if (edit.id == kGenerateKind) {
      const auto parsed = parse_generate_modifier_kind(*value);
      if (!parsed) return failure("unknown Generate modifier type");
      generate.kind = *parsed;
      if (generate.kind == GenerateModifierKind::halftone && generate.halftone.remap.empty())
        generate.halftone.remap = default_halftone_remap();
      if ((generate.kind == GenerateModifierKind::sdf_blend ||
           generate.kind == GenerateModifierKind::extrude) && generate.distance <= 0.0)
        generate.distance = std::max(1.0, std::abs(generate.distance));
    } else if (edit.id == kGenerateLineJoin) {
      const auto parsed = parse_generate_line_join(*value);
      if (!parsed) return failure("line join must be miter, round, or bevel");
      generate.line_join = *parsed;
    } else if (edit.id == kOutlineMode) {
      const auto parsed = parse_outline_output_mode(*value);
      if (!parsed) return failure("outline mode is invalid");
      generate.outline_mode = *parsed;
    } else if (edit.id == kOutlineAlignment || edit.id == kFlowAlignment) {
      const auto parsed = parse_outline_alignment(*value);
      if (!parsed) return failure("outline alignment is invalid");
      (edit.id == kFlowAlignment ? generate.trail_alignment : generate.alignment) = *parsed;
    } else if (edit.id == kExtrudeProjection) {
      const auto parsed = parse_extrude_projection(*value);
      if (!parsed) return failure("extrude projection is invalid");
      generate.projection = *parsed;
    } else if (edit.id == kGridPattern) {
      const auto parsed = parse_grid_split_pattern(*value);
      if (!parsed) return failure("Grid Split pattern is invalid");
      generate.grid_pattern = *parsed;
    } else if (edit.id == kGridOutput) {
      const auto parsed = parse_grid_split_output(*value);
      if (!parsed) return failure("Grid Split output is invalid");
      generate.grid_output = *parsed;
    } else if (edit.id == kGridFit) {
      const auto parsed = parse_grid_split_fit(*value);
      if (!parsed) return failure("Grid Split cell fit is invalid");
      generate.grid_fit = *parsed;
    } else if (edit.id == kResampleMode) {
      const auto parsed = parse_resample_mode(*value);
      if (!parsed) return failure("resample mode is invalid");
      generate.resample_mode = *parsed;
    } else if (edit.id == kTrimDistribution) {
      const auto parsed = parse_range_distribution(*value);
      if (!parsed) return failure("trim distribution is invalid");
      generate.distribution = *parsed;
    } else if (edit.id == kExtendMode) {
      const auto parsed = parse_extend_curve_mode(*value);
      if (!parsed) return failure("extension mode is invalid");
      generate.extend_mode = *parsed;
    } else if (edit.id == kSymmetryPattern) {
      const auto parsed = parse_symmetry_pattern(*value);
      if (!parsed) return failure("symmetry pattern is invalid");
      generate.symmetry_pattern = *parsed;
    } else {
      const auto parsed = parse_cloner_distribution(*value);
      if (!parsed) return failure("Invalid Cloner distribution");
      generate.cloner_distribution = *parsed;
    }
    return success();
  }

  const auto* value = std::get_if<double>(&edit.value);
  if (!value || !is_finite(*value)) return failure(edit.id + " requires a finite number");
  if (edit.id == kGridColumns || edit.id == kGridRows || edit.id == kGridSeed || edit.id == kGridDepth ||
      edit.id == kSymmetryAxes || edit.id == kSubdivideDivisions ||
      edit.id == kTriangulateTargetCount || edit.id == kFlowCopies ||
      edit.id == kFlowSeed || edit.id == kFlowWarpDetail ||
      edit.id == kConnectLinks ||
      edit.id == kClonerRadialCount || edit.id == kExtendFramesBack || edit.id == kExtendFramesForward) {
    double current{}, minimum = 1.0, maximum = 256.0;
    std::uint32_t* target{};
    if (edit.id == kGridColumns) target = &generate.columns;
    else if (edit.id == kGridDepth) { target = &generate.grid_depth; minimum = 0; maximum = kMaximumGridDepth; }
    else if (edit.id == kExtendFramesBack || edit.id == kExtendFramesForward) {
      target = edit.id == kExtendFramesBack ? &generate.extend_frames_back : &generate.extend_frames_forward;
      minimum = 0.0; maximum = kMaximumExtendStabilizationFrames;
    }
    else if (edit.id == kGridRows) target = &generate.rows;
    else if (edit.id == kGridSeed) { target = &generate.seed; minimum = 0.0; maximum = (std::numeric_limits<std::uint32_t>::max)(); }
    else if (edit.id == kSymmetryAxes) { target = &generate.symmetry_axes; maximum = 16.0; }
    else if (edit.id == kSubdivideDivisions) { target = &generate.subdivisions; minimum = 2.0; }
    else if (edit.id == kTriangulateTargetCount) target = &generate.target_triangles;
    else if (edit.id == kFlowCopies) target = &generate.trail_copies;
    else if (edit.id == kFlowSeed) { target = &generate.trail_seed; minimum = 0.0; maximum = (std::numeric_limits<std::uint32_t>::max)(); }
    else if (edit.id == kFlowWarpDetail) { target = &generate.trail_warp_detail; maximum = 32.0; }
    else if (edit.id == kConnectLinks) {
      target = &generate.connect_links;
      maximum = kMaximumConnectNearestLinks;
    } else {
      target = &generate.cloner_radial_count; minimum = 0.0; maximum = kMaximumClonerCount;
    }
    current = *target;
    const double next = edited(current, *value, edit.mode);
    if (!is_finite(next) || next < minimum || next > maximum || std::floor(next) != next)
      return failure("Generate count/seed requires an in-range integer");
    *target = static_cast<std::uint32_t>(next); return success();
  }
  double* target = (edit.id == kGenerateDistance || edit.id == kOverlapTrimGap) ? &generate.distance :
      edit.id == kOutlineOffset ? &generate.outline_offset :
      edit.id == kOutlineWidth ? &generate.outline_width :
      edit.id == kGenerateStrength ? &generate.strength :
      edit.id == kMorphProgress ? &generate.morph_progress :
      edit.id == kExtrudeDirection ? &generate.direction :
      edit.id == kExtrudeVanishingX ? &generate.vanishing_point.x :
      edit.id == kExtrudeVanishingY ? &generate.vanishing_point.y :
      edit.id == kExtrudeFocalLength ? &generate.focal_length :
      edit.id == kGridWidth ? &generate.grid_width :
      edit.id == kGridHeight ? &generate.grid_height :
      edit.id == kGridMinCellSize ? &generate.grid_min_cell_size :
      edit.id == kGridDetail ? &generate.grid_detail :
      edit.id == kGridSplitBias ? &generate.grid_split_bias :
      edit.id == kGridSplitProgress ? &generate.grid_split_progress :
      edit.id == kGridRandomOffsetX ? &generate.random_offset.x :
      edit.id == kGridRandomOffsetY ? &generate.random_offset.y :
      edit.id == kGridRandomScale ? &generate.random_scale :
      edit.id == kGridRandomScaleBias ? &generate.random_scale_bias :
      edit.id == kGridRandomRotation ? &generate.random_rotation :
      edit.id == kResampleTolerance ? &generate.tolerance :
      edit.id == kResampleSpacing ? &generate.spacing :
      edit.id == kRoundingRadius ? &generate.radius :
      edit.id == kTrimStart ? &generate.start :
      edit.id == kTrimEnd ? &generate.end :
      edit.id == kTrimOffset ? &generate.range_offset :
      edit.id == kExtendDistance ? &generate.extend_distance :
      edit.id == kSymmetryCenterX ? &generate.symmetry_center.x :
      edit.id == kSymmetryCenterY ? &generate.symmetry_center.y :
      edit.id == kSymmetryAngle ? &generate.symmetry_angle :
      edit.id == kSegmentizeLength ? &generate.segment_length :
      edit.id == kWeldDistance ? &generate.weld_distance :
      edit.id == kBridgeMaximumDistance ? &generate.bridge_max_distance :
      edit.id == kBridgeCurvature ? &generate.bridge_curvature :
      edit.id == kCloseGapsDistance ? &generate.close_gap_distance :
      edit.id == kDelaunayDensity ? &generate.delaunay_density :
      edit.id == kFlowStrength ? &generate.trail_strength :
      edit.id == kFlowNormalOffset ? &generate.trail_normal_offset :
      edit.id == kFlowProfileStart ? &generate.trail_profile[0] :
      edit.id == kFlowProfileMiddle ? &generate.trail_profile[1] :
      edit.id == kFlowProfileEnd ? &generate.trail_profile[2] :
      edit.id == kConnectMaximumDistance ? &generate.connect_max_distance :
      edit.id == kClonerRadialRadius ? &generate.cloner_radial_radius :
      edit.id == kClonerRadialStartAngle ? &generate.cloner_radial_start_angle :
      edit.id == kClonerRadialEndAngle ? &generate.cloner_radial_end_angle : nullptr;
  if (!target) return failure("unknown Generate property identifier: " + edit.id);
  *target = edited(*target, *value, edit.mode);
  if (!is_finite(*target)) return failure("relative Generate edit overflowed");
  if (edit.id == kGridMinCellSize && (*target < 1.0 || *target > 1e9))
    return failure("Minimum Cell Size must be 1..1e9");
  if ((edit.id == kGridDetail || edit.id == kGridSplitBias || edit.id == kGridSplitProgress) &&
      (*target < 0.0 || *target > 1.0))
    return failure("Grid Split Detail, Split Bias and Split Progress must be 0..1");
  if ((edit.id == kOutlineWidth || edit.id == kGridRandomScale || edit.id == kExtendDistance ||
       edit.id == kRoundingRadius || edit.id == kClonerRadialRadius || edit.id == kFlowStrength) && *target < 0.0)
    return failure("Generate value must be non-negative");
  if ((edit.id == kExtrudeFocalLength || edit.id == kGridWidth ||
       edit.id == kGridHeight || edit.id == kResampleTolerance ||
       edit.id == kResampleSpacing || edit.id == kSegmentizeLength ||
       edit.id == kWeldDistance || edit.id == kBridgeMaximumDistance ||
        edit.id == kCloseGapsDistance ||
       edit.id == kConnectMaximumDistance) && *target <= 0.0)
    return failure("Generate value must remain positive");
  if (edit.id == kGenerateDistance &&
      (generate.kind == GenerateModifierKind::sdf_blend ||
       generate.kind == GenerateModifierKind::extrude) && *target <= 0.0)
    return failure("blend/extrude distance must remain positive");
  if (edit.id == kOverlapTrimGap && *target < 0.0)
    return failure("Overlap Trim Gap must be non-negative");
  if (edit.id == kGenerateStrength && (*target < 0.0 || *target > 100.0))
    return failure("blend strength must be 0..100");
  if (edit.id == kMorphProgress && (*target < 0.0 || *target > 1.0))
    return failure("Morph progress must be 0..1");
  if (edit.id == kGridRandomScaleBias && (*target < -1.0 || *target > 1.0))
    return failure("scale bias must be -1..1");
  if ((edit.id == kTrimStart || edit.id == kTrimEnd ||
       edit.id == kDelaunayDensity ||
       edit.id == kFlowProfileStart || edit.id == kFlowProfileMiddle ||
       edit.id == kFlowProfileEnd) && (*target < 0.0 || *target > 1.0))
    return failure("Generate value must be normalized to 0..1");
  if (edit.id == kDelaunayDensity && *target < 0.01)
    return failure("Delaunay density must be at least 0.01");
  if (edit.id == kBridgeCurvature && std::abs(*target) > 1.0)
    return failure("bridge curvature must be -1..1");
  if (edit.id == kConnectMaximumDistance &&
      *target > kMaximumConnectNearestDistance)
    return failure("connection distance exceeds the supported maximum");
  return success();
}

}  // namespace vecto::core
