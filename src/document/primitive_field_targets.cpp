#include "vecto/core/primitive_field_targets.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/fractal_curve.hpp"
#include "vecto/core/growth_intent.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/pattern_grid.hpp"
#include "vecto/core/property_definitions.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vecto::core {
namespace {

struct Entry final {
  std::string_view id, label;
  double low, high;
  bool discrete;
  double (*read)(const PrimitiveIntent&);
  void (*write)(PrimitiveIntent&, double);
};

#define NUMBER(ID, LABEL, MEMBER, LOW, HIGH)                                                   \
  Entry{ID, LABEL, LOW, HIGH, false, [](const PrimitiveIntent& p) { return double(p.MEMBER); }, \
        [](PrimitiveIntent& p, double v) { p.MEMBER = v; }}
#define COUNT(ID, LABEL, MEMBER, LOW, HIGH)                                                    \
  Entry{ID, LABEL, LOW, HIGH, true, [](const PrimitiveIntent& p) { return double(p.MEMBER); },  \
        [](PrimitiveIntent& p, double v) { p.MEMBER = static_cast<decltype(p.MEMBER)>(v); }}

// Inspector order. Eligibility per kind is primitive_has_property's.
constexpr std::array kEntries{
    NUMBER(kPrimitiveSize, "Size", size, 0, 1e6),
    NUMBER(kPrimitiveWidth, "Width", width, 0, 1e6),
    NUMBER(kPrimitiveHeight, "Height", height, 0, 1e6),
    NUMBER(kPrimitiveRadius, "Radius", radius, 0, 1e6),
    COUNT(kPrimitiveRoseNumerator, "Numerator (p)", rose_numerator, 1, 64),
    COUNT(kPrimitiveRoseDenominator, "Denominator (q)", rose_denominator, 1, 64),
    COUNT(kPrimitiveMaurerRoseN, "n", maurer_rose_n, 1, 360),
    COUNT(kPrimitiveMaurerRoseD, "Step (d°)", maurer_rose_d, 1, 360),
    COUNT(kPrimitiveLissajousFrequencyX, "X Frequency", lissajous_frequency_x, 1, 64),
    COUNT(kPrimitiveLissajousFrequencyY, "Y Frequency", lissajous_frequency_y, 1, 64),
    NUMBER(kPrimitiveLissajousPhase, "Phase", lissajous_phase, -36000, 36000),
    COUNT(kPrimitiveHypocycloidCusps, "Cusps", hypocycloid_cusps, 3, 64),
    COUNT(kPrimitiveHypocycloidLevels, "Levels", hypocycloid_levels, 1, 62),
    NUMBER(kPrimitiveHypocycloidPhase, "Phase", hypocycloid_phase, -36000, 36000),
    COUNT(kPrimitiveFractalAlgorithm, "Algorithm", fractal_algorithm, 0, double(kFractalCurveDefinitions.size() - 1)),
    COUNT(kPrimitiveFractalOrder, "Order", fractal_order, 1, kFractalCurveMaxOrder),
    COUNT(kPrimitiveTetrominoShape, "Shape", tetromino_shape, 0, 6),
    NUMBER(kPrimitiveInnerRadius, "Inner Radius", inner_radius, 0, 1e6),
    NUMBER(kPrimitiveStartAngle, "Start Angle", start_angle, -36000, 36000),
    NUMBER(kPrimitiveSweepAngle, "Sweep Angle", sweep_angle, -36000, 36000),
    COUNT(kPrimitivePointCount, "Points", point_count, 3, 1024),
    NUMBER(kPrimitiveCornerRadius, "Corner Radius", corner_radius, 0, 1e6),
    NUMBER(kPrimitiveInnerCornerRadius, "Inner Corner Radius", inner_corner_radius, 0, 1e6),
    NUMBER(kPrimitiveThickness, "Thickness", thickness, 0, 1e6),
    NUMBER(kPrimitiveHeadLength, "Head Length", head_length, 0, 1e6),
    NUMBER(kPrimitiveHoleRadius, "Hole Radius", hole_radius, 0, 1e6),
    NUMBER(kPrimitiveTopWidth, "Top Width", top_width, 0, 1e6),
    NUMBER(kPrimitiveSkew, "Skew / Offset", skew, -1e6, 1e6),
    // Line Grid: segments and spacing keep the shared frame rules.
    Entry{kPrimitiveGridXSegments, "Segments X", 0, 256, true,
          [](const PrimitiveIntent& p) { return double(p.grid_x_segments); },
          [](PrimitiveIntent& p, double v) { set_primitive_grid_segments(p, true, static_cast<std::uint32_t>(v)); }},
    Entry{kPrimitiveGridYSegments, "Segments Y", 0, 256, true,
          [](const PrimitiveIntent& p) { return double(p.grid_y_segments); },
          [](PrimitiveIntent& p, double v) { set_primitive_grid_segments(p, false, static_cast<std::uint32_t>(v)); }},
    Entry{kPrimitiveGridSpacingX, "Spacing X", 0.01, 1e6, false,
          [](const PrimitiveIntent& p) { return primitive_grid_spacing(p).x; },
          [](PrimitiveIntent& p, double v) { set_primitive_grid_spacing(p, true, v); }},
    Entry{kPrimitiveGridSpacingY, "Spacing Y", 0.01, 1e6, false,
          [](const PrimitiveIntent& p) { return primitive_grid_spacing(p).y; },
          [](PrimitiveIntent& p, double v) { set_primitive_grid_spacing(p, false, v); }},
    NUMBER(kPrimitiveGridRandomOffsetX, "Random Move X", grid_random_offset.x, 0, 1e6),
    NUMBER(kPrimitiveGridRandomOffsetY, "Random Move Y", grid_random_offset.y, 0, 1e6),
    NUMBER(kPrimitiveGridRandomScale, "Random Scale", grid_random_scale, 0, 1),
    NUMBER(kPrimitiveGridRandomScaleBias, "Scale Bias", grid_random_scale_bias, -1, 1),
    NUMBER(kPrimitiveGridRandomRotation, "Random Rotation", grid_random_rotation, 0, 360),
    COUNT(kPrimitiveSeed, "Seed", seed, 0, 4294967295.0),
};
#undef COUNT
#undef NUMBER

const Entry* entry(std::string_view property) noexcept {
  const auto found = std::ranges::find(kEntries, property, &Entry::id);
  return found == kEntries.end() ? nullptr : &*found;
}

double bounded(double value, double low, double high, bool discrete) noexcept {
  value = std::clamp(value, low, high);
  return discrete ? std::round(value) : value;
}

}  // namespace

std::vector<PrimitiveFieldTarget> primitive_field_targets(const PrimitiveIntent& primitive) {
  std::vector<PrimitiveFieldTarget> targets;
  if ((primitive.kind == PrimitiveKind::qr_code || primitive.kind == PrimitiveKind::barcode)) return targets;
  for (const auto& value : kEntries) {
    if (!primitive_has_property(primitive, value.id)) continue;
    targets.push_back({value.id, primitive_property_label(primitive, value.id, value.label), value.low, value.high,
                       primitive_field_per_point(primitive.kind, value.id)});
    if (value.id == kPrimitiveHeight && primitive.kind == PrimitiveKind::pattern_grid)
      for (const auto& property : pattern_grid_properties())
        if (!property.boolean && pattern_grid_property_visible(property.id, primitive.pattern_grid))
          targets.push_back({property.id, property.label, property.minimum, property.maximum,
                             primitive_field_per_point(primitive.kind, property.id)});
  }
  return targets;
}

double primitive_field_value(const PrimitiveIntent& primitive, std::string_view property) noexcept {
  if (const auto* value = entry(property)) return value->read(primitive);
  if (const auto* grid = pattern_grid_property(property)) return grid->read(primitive.pattern_grid);
  return 0.0;
}

void set_primitive_field_value(PrimitiveIntent& primitive, std::string_view property, double value) noexcept {
  if (!std::isfinite(value)) return;
  if (const auto* found = entry(property)) {
    found->write(primitive, bounded(value, found->low, found->high, found->discrete));
  } else if (const auto* grid = pattern_grid_property(property)) {
    grid->write(primitive.pattern_grid, bounded(value, grid->minimum, grid->maximum, grid->discrete));
  }
}

std::optional<PrimitiveFieldSlot> primitive_field_slot(std::string_view property) noexcept {
  if (const auto* found = entry(property))
    return PrimitiveFieldSlot{found->id, static_cast<std::uint16_t>(found - kEntries.data())};
  const auto grid = pattern_grid_properties();
  if (const auto* found = pattern_grid_property(property))
    return PrimitiveFieldSlot{found->id, static_cast<std::uint16_t>(kEntries.size() + (found - grid.data()))};
  return std::nullopt;
}

double primitive_field_value(const PrimitiveIntent& primitive, PrimitiveFieldSlot slot) noexcept {
  if (slot.index < kEntries.size()) return kEntries[slot.index].read(primitive);
  return pattern_grid_properties()[slot.index - kEntries.size()].read(primitive.pattern_grid);
}

void set_primitive_field_value(PrimitiveIntent& primitive, PrimitiveFieldSlot slot, double value) noexcept {
  if (!std::isfinite(value)) return;
  if (slot.index < kEntries.size()) {
    const auto& found = kEntries[slot.index];
    found.write(primitive, bounded(value, found.low, found.high, found.discrete));
  } else {
    const auto& grid = pattern_grid_properties()[slot.index - kEntries.size()];
    grid.write(primitive.pattern_grid, bounded(value, grid.minimum, grid.maximum, grid.discrete));
  }
}

template <class Shape, class Known>
bool valid_targets(const Shape& shape, Known known) {
  return std::ranges::all_of(shape.field_assignments, [&](const FieldAssignment& layer) {
    return std::ranges::all_of(layer.target_properties, [&](const std::string& target) {
      return target == "*" || constraint_tag_property(target) || known(target);
    });
  });
}

bool valid_primitive_field_targets(const PrimitiveIntent& primitive) {
  if ((primitive.kind == PrimitiveKind::qr_code || primitive.kind == PrimitiveKind::barcode)) return primitive.field_assignments.empty();
  return valid_targets(primitive, [&](std::string_view target) {
    const auto* grid = pattern_grid_property(target);
    return (entry(target) || (grid && !grid->boolean)) && primitive_has_property(primitive, target);
  });
}

bool primitive_field_per_point(PrimitiveKind kind, std::string_view property) noexcept {
  using K = PrimitiveKind;
  if (kind == K::qr_code || kind == K::crescent) return false;
  if (kind == K::pattern_grid) {
    // The lattice transform, cell gaps and vertex variation act per point; the rest builds the mesh.
    constexpr std::string_view prefix = "primitive.pattern.";
    if (!property.starts_with(prefix)) return false;
    property.remove_prefix(prefix.size());
    for (const std::string_view member : {"size", "aspect", "shear", "rotation", "offset_x", "offset_y", "gap_x", "gap_y", "jitter"})
      if (property == member) return true;
    return false;
  }
  if (property == kPrimitiveCornerRadius && (kind == K::heart || kind == K::teardrop || kind == K::cloud)) return false;
  const auto* found = entry(property);
  return found && !found->discrete;
}

bool primitive_layer_defaults_per_point(const PrimitiveIntent& primitive, const FieldAssignment& layer) {
  return std::ranges::any_of(primitive_field_targets(primitive), [&](const PrimitiveFieldTarget& target) {
    return target.per_point && primitive_field_default_per_point(primitive.kind, target.property) &&
        field_assignment_affects(layer, target.property);
  });
}

bool primitive_field_default_per_point(PrimitiveKind kind, std::string_view property) noexcept {
  using K = PrimitiveKind;
  if (kind == K::lissajous) return property == kPrimitiveLissajousPhase;
  if (kind == K::hypocycloid) return property == kPrimitiveHypocycloidPhase;
  if (kind == K::pattern_grid) return property == "primitive.pattern.gap_x" || property == "primitive.pattern.gap_y";
  return kind == K::grid && (property == kPrimitiveGridRandomOffsetX || property == kPrimitiveGridRandomOffsetY ||
      property == kPrimitiveGridRandomScale || property == kPrimitiveGridRandomScaleBias ||
      property == kPrimitiveGridRandomRotation);
}

std::vector<PrimitiveFieldTarget> deformer_field_targets(const BendIntent& deformer) {
  using K = DeformerKind;
  if (deformer.kind == K::slice_extend) return {{kSliceExtendDistance, "Distance", -1e6, 1e6, true}};
  const std::string_view label = deformer.kind == K::noise ? "Displacement" :
      deformer.kind == K::fit_curve ? "Strength" :
      deformer.kind == K::curl ? "Curl" :
      deformer.kind == K::envelope || deformer.kind == K::grid_warp ? "Cage Deformation" :
      deformer.kind == K::perspective ? "Convergence" :
      deformer.kind == K::spline ? "Path Warp" :
      deformer.kind == K::bulge_pinch ? "Bulge / Pinch" :
      deformer.kind == K::circle_inversion ? "Circle Inversion" :
      deformer.kind == K::mobius ? "M\u00f6bius Transformation" :
      deformer.kind == K::julia ? "Julia Distance Warp" :
      deformer.kind == K::spirograph ? "Spirograph Radius" :
      deformer.kind == K::stroke_width ? "Scale" : "Deformation";
  std::vector<PrimitiveFieldTarget> targets{{kModifierFieldInfluence, label, 0, 1, true}};
  visit_deformer_field_parameters(deformer, deformer,
      [&](std::string_view id, std::string_view name, const auto&, auto, double low, double high, auto) {
    targets.push_back({id, name, low, high, true});
  });
  return targets;
}

std::vector<PrimitiveFieldTarget> generate_field_targets(const GenerateModifierIntent& generate) {
  using K = GenerateModifierKind;
  std::vector<PrimitiveFieldTarget> targets;
  // The kind's own parameters take any value; the evaluator clamps where it applies them.
  const auto add = [&](std::string_view property, std::string_view label) {
    targets.push_back({property, label, -1e9, 1e9, true});
  };
  const auto visited = [&] {
    visit_generate_field_parameters(generate, generate,
        [&](std::string_view id, std::string_view name, const auto&, auto, double low, double high, auto) {
      targets.push_back({id, name, low, high, true});
    });
    if (generate.kind == K::trim) visit_trim_field_targets([&](std::string_view id, std::string_view name) { add(id, name); });
  };
  if (is_growth_kind(generate.kind)) {
    visited();
    return targets;
  }
  switch (generate.kind) {
    case K::edge_highlight: break;
    case K::path_offset: add(kGenerateDistance, "Distance"); return targets;
    case K::path_outline:
      add(kOutlineWidth, "Width");
      add(kOutlineOffset, "Offset");
      return targets;
    case K::sdf_blend:
      add(kGenerateDistance, "Fusion Distance");
      add(kGenerateStrength, "Blend Strength");
      return targets;
    case K::extrude:
      add(kGenerateDistance, "Distance");
      add(kExtrudeDirection, "Direction");
      return targets;
    case K::grid_split:
      add(kGridRandomOffsetX, "Position X");
      add(kGridRandomScale, "Scale");
      add(kGridRandomRotation, "Rotation");
      break;
    case K::resampler:
      if (generate.resample_mode == ResampleMode::adaptive) add(kResampleTolerance, "Tolerance");
      else add(kResampleSpacing, "Spacing");
      if (generate.interpolation.mode == CurveInterpolation::smooth) add(kResampleTension, "Tension");
      return targets;
    case K::rounding: add(kRoundingRadius, "Radius"); return targets;
    case K::vertex_bevel: add(kVertexBevelRadius, "Radius"); return targets;
    case K::bezier_handles:
      add(kBezierHandlesAnchorSize, "Anchor Size");
      add(kBezierHandlesHandleSize, "Handle Size");
      add(kBezierHandlesTangentLength, "Tangent Length");
      return targets;
    case K::trim:
      add(kTrimStart, "Start");
      add(kTrimEnd, "End");
      add(kTrimOffset, "Path Offset");
      break;
    case K::extend_curve: add(kExtendDistance, "Extension Distance"); return targets;
    case K::cross_cut: add(kCrossCutGapSize, "Gap Size"); return targets;
    case K::overlap_trim: add(kOverlapTrimGap, "Gap"); return targets;
    case K::symmetry: add(kSymmetryAngle, "Axis Angle"); return targets;
    case K::subdivide:
      add(kSubdivideDivisions, "Divisions");
      if (generate.interpolation.mode == CurveInterpolation::smooth) add(kSubdivideTension, "Tension");
      return targets;
    case K::segmentize:
      add(kSegmentizeLength, "Segment Length");
      if (generate.interpolation.mode == CurveInterpolation::smooth) add(kSegmentizeTension, "Tension");
      return targets;
    case K::interpolate:
      add(kInterpolateStrength, "Strength");
      if (generate.interpolate.mode == CurveInterpolation::smooth) add(kInterpolateTension, "Tension");
      return targets;
    case K::weld: add(kWeldDistance, "Weld Distance"); return targets;
    case K::bridge:
      add(kBridgeMaximumDistance, "Maximum Distance");
      add(kBridgeCurvature, "Curvature");
      return targets;
    case K::close_gaps: add(kCloseGapsDistance, "Gap Distance"); return targets;
    case K::triangulate: add(kTriangulateTargetCount, "Triangle Count"); return targets;
    case K::delaunay: add(kDelaunayDensity, "Density"); return targets;
    case K::puzzle: break;
    case K::flow_trails:
      add(kFlowStrength, "Trail Strength");
      add(kScalarNoiseFrequency, "Noise Frequency");
      add(kFlowCopies, "Copies");
      break;
    default: return targets;
  }
  // Edge Highlight, Grid Split, Trim and Flow Trails add their visited parameters.
  visited();
  return targets;
}

}  // namespace vecto::core
