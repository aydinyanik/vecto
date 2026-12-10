#include "cloner_property_editor.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"

#include <charconv>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {
namespace {

ActionResult ok() { return {true, {}}; }
ActionResult fail(std::string message) { return {false, std::move(message)}; }

double edited(double current, double value, PropertyEditMode mode) {
  if (mode == PropertyEditMode::add) return current + value;
  if (mode == PropertyEditMode::multiply) return current * value;
  return value;
}

template <typename Enum>
bool parse_enum(const PropertyValue& value, unsigned maximum, Enum& output) {
  const auto* text = std::get_if<std::string>(&value);
  if (!text) return false;
  unsigned number{};
  const auto parsed = std::from_chars(text->data(), text->data() + text->size(), number);
  if (parsed.ec != std::errc{} || parsed.ptr != text->data() + text->size() || number > maximum)
    return false;
  output = static_cast<Enum>(number);
  return true;
}

bool convert_grid_spacing(PointGenerationIntent& value, ClonerGridSpacingMode mode) {
  if (value.cloner_grid_spacing_mode == mode) return true;
  const auto steps_of = [](std::uint32_t count) { return count > 0 ? count - 1 : 0u; };
  const auto x_steps = steps_of(value.cloner_grid_count_x);
  const auto y_steps = steps_of(value.cloner_grid_count_y);
  const auto z_steps = steps_of(value.cloner_grid_count_z);
  const bool endpoint = mode == ClonerGridSpacingMode::end_point;
  const auto additive = [&](double current, std::uint32_t steps) {
    return steps == 0 ? current : endpoint ? current * steps : current / steps;
  };
  const auto scale = [&](double current, std::uint32_t steps) -> std::optional<double> {
    if (steps == 0) return current;
    if (endpoint) return std::pow(current, static_cast<double>(steps));
    if (current < 0.0 && steps % 2 == 0) return std::nullopt;
    return current < 0.0 ? -std::pow(-current, 1.0 / steps)
                         : std::pow(current, 1.0 / steps);
  };
  // Converts one step transform; fails without writing when a scale has no real root.
  const auto convert_step = [&](const ClonerStepTransform& step, std::uint32_t steps) {
    const auto sx = scale(step.scale.x, steps);
    const auto sy = scale(step.scale.y, steps);
    const auto sz = scale(step.spatial.scale_z, steps);
    if (!sx || !sy || !sz) return std::optional<ClonerStepTransform>{};
    auto converted = step;
    converted.position = {additive(step.position.x, steps), additive(step.position.y, steps)};
    converted.rotation = additive(step.rotation, steps);
    converted.scale = {*sx, *sy};
    converted.spatial.position_z = additive(step.spatial.position_z, steps);
    converted.spatial.rotation_x = additive(step.spatial.rotation_x, steps);
    converted.spatial.rotation_y = additive(step.spatial.rotation_y, steps);
    converted.spatial.scale_z = *sz;
    return std::optional{converted};
  };
  const auto x_step = convert_step(value.cloner_grid_x_step, x_steps);
  const auto y_step = convert_step(value.cloner_grid_y_step, y_steps);
  const auto z_step = convert_step(value.cloner_grid_z_step, z_steps);
  if (!x_step || !y_step || !z_step) return false;
  value.cloner_grid_spacing = {additive(value.cloner_grid_spacing.x, x_steps),
                               additive(value.cloner_grid_spacing.y, y_steps)};
  value.cloner_grid_spacing_z = additive(value.cloner_grid_spacing_z, z_steps);
  value.cloner_grid_x_step = *x_step;
  value.cloner_grid_y_step = *y_step;
  value.cloner_grid_z_step = *z_step;
  value.cloner_grid_spacing_mode = mode;
  return true;
}

}  // namespace

ActionResult apply_cloner_property_edit(PointGenerationIntent& value,
                                        const PropertyEdit& edit) {
  if(edit.id=="cloner.transform.color") {
    const auto* color=std::get_if<Color>(&edit.value);if(!color||!valid_color(*color))return fail("Invalid point color");
    value.cloner_color=*color;return ok();
  }
  if(edit.id=="cloner.transform.value"||edit.id=="cloner.transform.opacity") {
    const auto* number=std::get_if<double>(&edit.value);if(!number)return fail("Expected a number");
    auto& target=edit.id=="cloner.transform.value"?value.cloner_value:value.cloner_opacity;
    const double next=edited(target,*number,edit.mode);
    if(!is_finite(next)||next<0||next>1)return fail("Value must be between zero and one");
    target=next;return ok();
  }
  if (edit.id == kClonerDistribution) {
    const auto* text = std::get_if<std::string>(&edit.value);
    const auto parsed = text ? parse_cloner_distribution(*text) : std::nullopt;
    if (!parsed) return fail("Cloner distribution is invalid");
    value.cloner_distribution = *parsed;
    return ok();
  }
  if (edit.id == kClonerSourceMode) {
    return parse_enum(edit.value, 1, value.cloner_source_mode) ? ok() : fail("Source Mode is invalid");
  }
#define VECTO_LAYOUT_NUMBER(ID, KEY, MEMBER, LABEL, DEFAULT) \
  if (edit.id == ID) { const auto* n = std::get_if<double>(&edit.value); \
    if (!n || !is_finite(*n)) return fail("Expected a finite number"); \
    const auto next = edited(value.MEMBER, *n, edit.mode); \
    if (!is_finite(next) || (edit.id == kClonerSpiralInnerRadius && next < 0)) return fail("Invalid layout value"); \
    value.MEMBER = next; return ok(); }
#define VECTO_LAYOUT_COUNT(ID, KEY, MEMBER, LABEL, DEFAULT) \
  if (edit.id == ID) { const auto* n = std::get_if<double>(&edit.value); \
    if (!n || !is_finite(*n)) return fail("Expected a finite count"); \
    const auto next = edited(value.MEMBER, *n, edit.mode); \
    if (next < 0 || next > kMaximumClonerCount || std::floor(next) != next) return fail("Layout population exceeds 1000000"); \
    value.MEMBER = static_cast<std::uint32_t>(next); return ok(); }
#define VECTO_LAYOUT_BOOL(ID, KEY, MEMBER, ...) \
  if (edit.id == ID) { const auto* b = std::get_if<bool>(&edit.value); \
    if (!b) { return fail("Expected a Boolean"); } value.MEMBER = *b; return ok(); }
#define VECTO_LAYOUT_ENUM(ID, KEY, MEMBER, LABEL, TYPE, DEFAULT, MAX) \
  if (edit.id == ID) return parse_enum(edit.value, MAX, value.MEMBER) ? ok() : fail("Invalid layout mode");
#include "vecto/core/point_layout_properties.inc"
#undef VECTO_LAYOUT_NUMBER
#undef VECTO_LAYOUT_COUNT
#undef VECTO_LAYOUT_BOOL
#undef VECTO_LAYOUT_ENUM
  if (edit.id == kClonerGridSpacingMode) {
    ClonerGridSpacingMode mode{};
    return parse_enum(edit.value, 1, mode) && convert_grid_spacing(value, mode)
        ? ok() : fail("Grid spacing conversion is invalid");
  }
#define VECTO_CLONER_ENUM(ID, MEMBER, MAXIMUM) \
  if (edit.id == ID) return parse_enum(edit.value, MAXIMUM, value.MEMBER) ? ok() : fail(edit.id + " is invalid")
  VECTO_CLONER_ENUM(kClonerAppearanceScope, cloner_appearance_scope, 1);
  VECTO_CLONER_ENUM(kClonerViewportDisplay, cloner_viewport_display, 4);
  VECTO_CLONER_ENUM(kClonerGridAnchor, cloner_grid_anchor, 8);
  VECTO_CLONER_ENUM(kClonerRadialOrientation, cloner_radial_orientation, 2);
  VECTO_CLONER_ENUM(kClonerRadialSingle, cloner_radial_single_copy, 2);
  if (edit.id == kClonerAreaShape) {
    ClonerAreaShape shape{};
    if (!parse_enum(edit.value, 8, shape)) return fail("Grid shape is invalid");
    const auto previous = value.cloner_area_shape;
    value.cloner_area_shape = shape;
    if (shape != ClonerAreaShape::reference) value.cloner_area_reference.reset();
    if (shape == ClonerAreaShape::circle || shape == ClonerAreaShape::donut) {
      value.cloner_area_linked_radii = true;
      value.cloner_area_radius.y = value.cloner_area_radius.x;
    }
    if (shape == ClonerAreaShape::donut && previous != ClonerAreaShape::donut)
      value.cloner_area_inner_radius = value.cloner_area_radius.x * 0.5;
    else if (shape != ClonerAreaShape::donut) value.cloner_area_inner_radius = 0.0;
    return ok();
  }
  VECTO_CLONER_ENUM(kClonerAreaPlacement, cloner_area_placement, 1);
  if (edit.id == kClonerAreaAmount) {
    ClonerAreaAmount amount{};
    if (!parse_enum(edit.value, 1, amount)) return fail("Area amount is invalid");
    if (amount != value.cloner_area_amount) {
      double area = 4.0 * value.cloner_area_radius.x * value.cloner_area_radius.y;
      if (value.cloner_area_shape == ClonerAreaShape::ellipse || value.cloner_area_shape == ClonerAreaShape::circle)
        area = std::numbers::pi * value.cloner_area_radius.x * value.cloner_area_radius.y;
      if (value.cloner_area_shape == ClonerAreaShape::donut)
        area = std::numbers::pi * std::max(0.0, value.cloner_area_radius.x * value.cloner_area_radius.x -
            value.cloner_area_inner_radius * value.cloner_area_inner_radius);
      if (value.cloner_area_shape == ClonerAreaShape::hexagon)
        area = 3.0 * value.cloner_area_radius.x * value.cloner_area_radius.y;
      if (value.cloner_area_shape == ClonerAreaShape::triangle ||
          value.cloner_area_shape == ClonerAreaShape::triangle_inverted)
        area = 2.0 * value.cloner_area_radius.x * value.cloner_area_radius.y;
      if (value.cloner_area_shape == ClonerAreaShape::reference) area = 0.0;
      if (area > 0.0) {
        if (amount == ClonerAreaAmount::density)
          value.cloner_area_density = std::min(1.0e6, value.cloner_area_count * 10000.0 / area);
        else value.cloner_area_count = static_cast<std::uint32_t>(std::min<double>(
            kMaximumClonerCount, std::round(area * value.cloner_area_density / 10000.0)));
      }
    }
    value.cloner_area_amount = amount;
    return ok();
  }
  VECTO_CLONER_ENUM(kClonerPathRangeScope, cloner_path_range_scope, 1);
  VECTO_CLONER_ENUM(kClonerPathMethod, cloner_path_method, 3);
  VECTO_CLONER_ENUM(kClonerPathOrientation, cloner_path_orientation, 1);
  VECTO_CLONER_ENUM(kClonerPathSingle, cloner_path_single_copy, 2);
#undef VECTO_CLONER_ENUM

#define VECTO_CLONER_BOOL(ID, MEMBER) \
  if (edit.id == ID) { const auto* boolean = std::get_if<bool>(&edit.value); \
    if (!boolean) { return fail(edit.id + " requires a Boolean value"); } value.MEMBER = *boolean; return ok(); }
  VECTO_CLONER_BOOL(kClonerResetCoordinates, cloner_reset_coordinates);
  VECTO_CLONER_BOOL(kClonerUseBaseline, cloner_use_baseline);
  VECTO_CLONER_BOOL(kClonerShowIndices, cloner_show_indices);
  VECTO_CLONER_BOOL(kClonerShowReference, cloner_show_reference);
  VECTO_CLONER_BOOL(kClonerGridWrapOffsets, cloner_grid_wrap_offsets);
  VECTO_CLONER_BOOL(kClonerRadialFlip, cloner_radial_flip_direction);
  VECTO_CLONER_BOOL(kClonerPathPerSegment, cloner_path_per_segment);
  VECTO_CLONER_BOOL(kClonerPathLoop, cloner_path_loop);
  VECTO_CLONER_BOOL(kClonerPathReverse, cloner_path_reverse);
  VECTO_CLONER_BOOL(kClonerPointCloudUseRotation, cloner_point_cloud_use_rotation);
  if (edit.id == kClonerRadialLinkedRadii) {
    const auto* boolean = std::get_if<bool>(&edit.value);
    if (!boolean) return fail("Link Radii requires a Boolean value");
    value.cloner_radial_linked_radii = *boolean;
    if (*boolean) value.cloner_radial_radius_y = value.cloner_radial_radius;
    return ok();
  }
  if (edit.id == kClonerRadialAlign) {
    const auto* boolean = std::get_if<bool>(&edit.value);
    if (!boolean) return fail("Align requires a Boolean value");
    value.cloner_radial_align = *boolean;
    value.cloner_radial_orientation = *boolean ? ClonerRadialOrientation::radial
                                                : ClonerRadialOrientation::fixed;
    if (*boolean) value.cloner_radial_flip_direction = false;
    return ok();
  }
#undef VECTO_CLONER_BOOL

  if (edit.id == kClonerAreaReference || edit.id == kClonerPathReference ||
      edit.id == kClonerPointCloudReference) {
    const auto* text = std::get_if<std::string>(&edit.value);
    if (!text || (!text->empty() && !is_uuid_v7(*text))) return fail("Cloner reference is invalid");
    std::optional<Uuid>* target = edit.id == kClonerAreaReference ? &value.cloner_area_reference :
        edit.id == kClonerPathReference ? &value.cloner_path_reference : &value.cloner_point_cloud_reference;
    *target = text->empty() ? std::nullopt : std::optional<Uuid>{Uuid{*text}};
    if (edit.id == kClonerAreaReference && !text->empty()) {
      value.cloner_area_shape = ClonerAreaShape::reference;
      value.cloner_area_linked_radii = false;
      value.cloner_area_inner_radius = 0.0;
    }
    return ok();
  }

  const auto* number = std::get_if<double>(&edit.value);
  if (!number || !is_finite(*number)) return fail(edit.id + " requires a finite number");
  if (edit.id == kClonerRadialCount ||
      edit.id == kClonerGridCountX || edit.id == kClonerGridCountY || edit.id == kClonerGridCountZ ||
      edit.id == kClonerAreaCount || edit.id == kClonerPathCount) {
    std::uint32_t* target = edit.id == kClonerRadialCount ? &value.cloner_radial_count :
        edit.id == kClonerGridCountX ? &value.cloner_grid_count_x :
        edit.id == kClonerGridCountY ? &value.cloner_grid_count_y :
        edit.id == kClonerGridCountZ ? &value.cloner_grid_count_z :
        edit.id == kClonerAreaCount ? &value.cloner_area_count : &value.cloner_path_count;
    const double next = edited(*target, *number, edit.mode);
    if (next < 0.0 || next > kMaximumClonerCount || std::floor(next) != next)
      return fail("Cloner count must be an integer from 0 to 1000000");
    const bool grid_count = edit.id == kClonerGridCountX || edit.id == kClonerGridCountY ||
        edit.id == kClonerGridCountZ;
    if (grid_count) {
      auto counts = value;
      auto* edited_count = edit.id == kClonerGridCountX ? &counts.cloner_grid_count_x :
          edit.id == kClonerGridCountY ? &counts.cloner_grid_count_y : &counts.cloner_grid_count_z;
      *edited_count = static_cast<std::uint32_t>(next);
      const auto population = static_cast<std::uint64_t>(std::max(1u, counts.cloner_grid_count_x)) *
          std::max(1u, counts.cloner_grid_count_y) * std::max(1u, counts.cloner_grid_count_z);
      if (population > kMaximumClonerCount)
        return fail("The complete Grid population exceeds 1000000 occurrences");
    }
    *target = static_cast<std::uint32_t>(next); return ok();
  }
  if (edit.id == kClonerSourceSeed || edit.id == kClonerRadialSeed ||
      edit.id == kClonerAreaSeed || edit.id == kClonerPathSeed ||
      edit.id == kClonerPointCloudSeed || edit.id == kClonerPathContour) {
    std::int32_t* target = edit.id == kClonerSourceSeed ? &value.cloner_source_seed :
        edit.id == kClonerRadialSeed ? &value.cloner_radial_seed :
        edit.id == kClonerAreaSeed ? &value.cloner_area_seed :
        edit.id == kClonerPathSeed ? &value.cloner_path_seed :
        edit.id == kClonerPointCloudSeed ? &value.cloner_point_cloud_seed : &value.cloner_path_contour;
    const double next = edited(*target, *number, edit.mode);
    if (next < std::numeric_limits<std::int32_t>::min() ||
        next > std::numeric_limits<std::int32_t>::max() || std::floor(next) != next)
      return fail("Cloner seed/contour must be an in-range integer");
    *target = static_cast<std::int32_t>(next); return ok();
  }

  double* target = edit.id == kClonerPositionX ? &value.cloner_position.x :
      edit.id == kClonerPositionY ? &value.cloner_position.y :
      edit.id == kClonerRotation ? &value.cloner_rotation :
      edit.id == kClonerScaleX ? &value.cloner_scale.x :
      edit.id == kClonerScaleY ? &value.cloner_scale.y :
      edit.id == kClonerPositionZ ? &value.cloner_spatial.position_z :
      edit.id == kClonerRotationX ? &value.cloner_spatial.rotation_x :
      edit.id == kClonerRotationY ? &value.cloner_spatial.rotation_y :
      edit.id == kClonerScaleZ ? &value.cloner_spatial.scale_z :
      edit.id == kClonerGridSpacingZ ? &value.cloner_grid_spacing_z :
      edit.id == kClonerGridXStepPositionZ ? &value.cloner_grid_x_step.spatial.position_z :
      edit.id == kClonerGridXStepRotationX ? &value.cloner_grid_x_step.spatial.rotation_x :
      edit.id == kClonerGridXStepRotationY ? &value.cloner_grid_x_step.spatial.rotation_y :
      edit.id == kClonerGridXStepScaleZ ? &value.cloner_grid_x_step.spatial.scale_z :
      edit.id == kClonerGridYStepPositionZ ? &value.cloner_grid_y_step.spatial.position_z :
      edit.id == kClonerGridYStepRotationX ? &value.cloner_grid_y_step.spatial.rotation_x :
      edit.id == kClonerGridYStepRotationY ? &value.cloner_grid_y_step.spatial.rotation_y :
      edit.id == kClonerGridYStepScaleZ ? &value.cloner_grid_y_step.spatial.scale_z :
      edit.id == kClonerGridZStepPositionX ? &value.cloner_grid_z_step.position.x :
      edit.id == kClonerGridZStepPositionY ? &value.cloner_grid_z_step.position.y :
      edit.id == kClonerGridZStepPositionZ ? &value.cloner_grid_z_step.spatial.position_z :
      edit.id == kClonerGridZStepRotation ? &value.cloner_grid_z_step.rotation :
      edit.id == kClonerGridZStepRotationX ? &value.cloner_grid_z_step.spatial.rotation_x :
      edit.id == kClonerGridZStepRotationY ? &value.cloner_grid_z_step.spatial.rotation_y :
      edit.id == kClonerGridZStepScaleX ? &value.cloner_grid_z_step.scale.x :
      edit.id == kClonerGridZStepScaleY ? &value.cloner_grid_z_step.scale.y :
      edit.id == kClonerGridZStepScaleZ ? &value.cloner_grid_z_step.spatial.scale_z :
      edit.id == kClonerGridSpacingX ? &value.cloner_grid_spacing.x :
      edit.id == kClonerGridSpacingY ? &value.cloner_grid_spacing.y :
      edit.id == kClonerGridOddRowX ? &value.cloner_grid_odd_row_x_offset :
      edit.id == kClonerGridEvenRowX ? &value.cloner_grid_even_row_x_offset :
      edit.id == kClonerGridOddColumnY ? &value.cloner_grid_odd_column_y_offset :
      edit.id == kClonerGridEvenColumnY ? &value.cloner_grid_even_column_y_offset :
      edit.id == kClonerGridXStepPositionX ? &value.cloner_grid_x_step.position.x :
      edit.id == kClonerGridXStepPositionY ? &value.cloner_grid_x_step.position.y :
      edit.id == kClonerGridXStepRotation ? &value.cloner_grid_x_step.rotation :
      edit.id == kClonerGridXStepScaleX ? &value.cloner_grid_x_step.scale.x :
      edit.id == kClonerGridXStepScaleY ? &value.cloner_grid_x_step.scale.y :
      edit.id == kClonerGridYStepPositionX ? &value.cloner_grid_y_step.position.x :
      edit.id == kClonerGridYStepPositionY ? &value.cloner_grid_y_step.position.y :
      edit.id == kClonerGridYStepRotation ? &value.cloner_grid_y_step.rotation :
      edit.id == kClonerGridYStepScaleX ? &value.cloner_grid_y_step.scale.x :
      edit.id == kClonerGridYStepScaleY ? &value.cloner_grid_y_step.scale.y :
      edit.id == kClonerRadialRadius ? &value.cloner_radial_radius :
      edit.id == kClonerRadialRadiusY ? &value.cloner_radial_radius_y :
      edit.id == kClonerRadialStartAngle ? &value.cloner_radial_start_angle :
      edit.id == kClonerRadialEndAngle ? &value.cloner_radial_end_angle :
      edit.id == kClonerRadialNormalOffset ? &value.cloner_radial_normal_offset :
      edit.id == kClonerRadialPhase ? &value.cloner_radial_phase :
      edit.id == kClonerRadialVariation ? &value.cloner_radial_angular_variation :
      edit.id == kClonerAreaInnerRadius ? &value.cloner_area_inner_radius :
      edit.id == kClonerAreaSpacingX ? &value.cloner_area_spacing.x :
      edit.id == kClonerAreaSpacingY ? &value.cloner_area_spacing.y :
      edit.id == kClonerAreaOddRowOffset ? &value.cloner_area_odd_row_offset :
      edit.id == kClonerAreaEvenRowOffset ? &value.cloner_area_even_row_offset :
      edit.id == kClonerAreaPhaseX ? &value.cloner_area_phase.x :
      edit.id == kClonerAreaPhaseY ? &value.cloner_area_phase.y :
      edit.id == kClonerAreaDensity ? &value.cloner_area_density :
      edit.id == kClonerPathStep ? &value.cloner_path_step :
      edit.id == kClonerPathStart ? &value.cloner_path_start :
      edit.id == kClonerPathEnd ? &value.cloner_path_end :
      edit.id == kClonerPathAlongOffset ? &value.cloner_path_along_offset :
      edit.id == kClonerPathSpeed ? &value.cloner_path_speed :
      edit.id == kClonerPathSpeedVariation ? &value.cloner_path_speed_variation :
      edit.id == kClonerPathNormalOffset ? &value.cloner_path_normal_offset :
      edit.id == kClonerPathVariation ? &value.cloner_path_offset_variation :
      edit.id == kClonerPointCloudDensity ? &value.cloner_point_cloud_density : nullptr;
  if (edit.id == kClonerAreaWidth || edit.id == kClonerAreaHeight) {
    target = edit.id == kClonerAreaWidth ? &value.cloner_area_radius.x : &value.cloner_area_radius.y;
    const double next = edited(*target * 2.0, *number, edit.mode);
    if (next < 0.0) return fail("Area size must be non-negative");
    *target = next * 0.5;
    if (edit.id == kClonerAreaWidth && value.cloner_area_linked_radii)
      value.cloner_area_radius.y = *target;
    return ok();
  }
  if (!target) return fail("unknown Cloner property identifier: " + edit.id);
  const double next = edited(*target, *number, edit.mode);
  if (!is_finite(next)) return fail("relative Cloner edit overflowed");
  const bool nonnegative = edit.id == kClonerRadialRadius || edit.id == kClonerRadialRadiusY ||
      edit.id == kClonerAreaInnerRadius || edit.id == kClonerAreaDensity ||
      edit.id == kClonerPathSpeedVariation ||
      edit.id == kClonerPointCloudDensity;
  const bool positive = edit.id == kClonerAreaSpacingX || edit.id == kClonerAreaSpacingY ||
      edit.id == kClonerPathStep;
  if ((nonnegative && next < 0.0) || (positive && next <= 0.0))
    return fail("Cloner value is outside its valid range");
  if ((edit.id == kClonerPathStart || edit.id == kClonerPathEnd ||
       edit.id == kClonerPointCloudDensity) && (next < 0.0 || next > 1.0))
    return fail("Cloner value must be normalized to 0..1");
  *target = next;
  if (edit.id == kClonerRadialRadius && value.cloner_radial_linked_radii)
    value.cloner_radial_radius_y = next;
  if (edit.id == kClonerRadialRadiusY && value.cloner_radial_linked_radii)
    value.cloner_radial_radius = next;
  return ok();
}

}  // namespace vecto::core
