#pragma once

#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/field_vector_targets.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace vecto::core {

// Field-only addresses for evaluated profile outputs, not new authored values.
inline constexpr std::string_view kTrimCountField = "trim.field.count";
inline constexpr std::string_view kTrimLengthField = "trim.field.length";
inline constexpr std::string_view kTrimSpeedScaleField = "trim.field.speed_scale";

template<class Value>
void assign_modifier_field_value(Value& target, double value, double low, double high) {
  if (!std::isfinite(value)) return;
  value = std::clamp(value, low, high);
  if constexpr (std::is_integral_v<Value> || std::is_enum_v<Value>) value = std::round(value);
  target = static_cast<Value>(value);
}

// Secondary deformer channels. The base is the animation-sampled intent; only
// the disposable output is written. Shared by sampling, validation and the UI.
template<class Intent, class Visitor>
void visit_deformer_field_parameters(Intent& out, const BendIntent& base, Visitor&& visit) {
#define FIELD(ID, LABEL, MEMBER, LOW, HIGH, NEUTRAL) \
  visit(ID, LABEL, out.MEMBER, base.MEMBER, double(LOW), double(HIGH), double(NEUTRAL))
  switch (base.kind) {
    case DeformerKind::bend:
      FIELD(kBendStart, "Start Limit", start, 0, 1, 0);
      FIELD(kBendEnd, "End Limit", end, 0, 1, 0);
      break;
    case DeformerKind::wave:
      FIELD(kDeformerFrequency, "Frequency", frequency, 0, 1e6, 0);
      FIELD(kDeformerPhase, "Phase", phase, -360000, 360000, 0);
      FIELD(kWaveSkew, "Skew", wave.skew, -100, 100, 0);
      // Matches the inspector: Sine and Loop have nothing to round, only Scallop has arcs.
      if (base.wave.waveform != WaveWaveform::sine && base.wave.waveform != WaveWaveform::loop)
        FIELD(kWaveRoundness, "Roundness", wave.roundness, 0, 100, 0);
      if (base.wave.waveform == WaveWaveform::scallop)
        FIELD(kWaveFullness, "Fullness", wave.fullness, 0, 100, 0);
      break;
    case DeformerKind::perspective:
      FIELD(kPerspectiveHorizontal, "Horizontal", perspective_horizontal, -1e6, 1e6, 0);
      FIELD(kPerspectiveVertical, "Vertical", perspective_vertical, -1e6, 1e6, 0);
      break;
    case DeformerKind::fit_curve:
      FIELD(kFitCurvePreservation, "Shape Preservation", fit_curve.preservation, 0, 100, 0);
      break;
    case DeformerKind::rig_binding:
      if (base.rig_binding.method == RigBindingMethod::mesh)
        FIELD(kRigMeshStiffness, "Stiffness", rig_binding.stiffness, 0, 1, 0);
      break;
    case DeformerKind::slice_extend:
      FIELD(kSliceExtendDistance, "Distance", slice_extend.distance, -1e6, 1e6, 0);
      break;
    case DeformerKind::inflate:
      FIELD(kInflateStrength, "Strength", inflate.strength, 0, 100, 0);
      break;
    case DeformerKind::noise:
      FIELD(kScalarNoiseFrequency, "Frequency", noise.frequency, .01, kScalarNoiseMaxFrequency, 0);
      FIELD(kNoiseOffset, "Offset", noise_offset, -.5, .5, 0);
      FIELD(kNoiseAngle, "Angle", noise_direction, -360000, 360000, 0);
      FIELD(kScalarNoiseOctaves, "Detail", noise.octaves, 1, 8, 0);
      FIELD(kScalarNoiseRoughness, "Roughness", noise.roughness, 0, 1, 0);
      FIELD(kScalarNoiseSeed, "Seed", noise.seed, -2147483648.0, 2147483647, 0);
      FIELD(kNoiseIterations, "Iterations", noise_iterations, 1, 128, 0);
      FIELD(kScalarNoiseCellularOutput, "Cellular Output", noise.cellular_output, 0, 6, 0);
      FIELD(kScalarNoiseCellularMetric, "Cellular Metric", noise.cellular_metric, 0, 3, 0);
      FIELD(kScalarNoiseMinkowski, "Minkowski Exponent", noise.minkowski_exponent, 1, 8, 1);
      FIELD(kScalarNoiseSmoothness, "Cellular Smoothness", noise.cellular_smoothness, 0, 1, 0);
      FIELD(kScalarNoiseGaborBandwidth, "Gabor Bandwidth", noise.gabor_bandwidth, .1, 1, 0);
      FIELD(kScalarNoiseGaborFrequency, "Gabor Kernel Frequency", noise.gabor_frequency, 0, 16, 0);
      FIELD(kScalarNoiseGaborAnisotropy, "Gabor Anisotropy", noise.gabor_anisotropy, 1, 8, 1);
      FIELD(kScalarNoiseGaborAngle, "Gabor Kernel Angle", noise.gabor_angle, -1e6, 1e6, 0);
      break;
    case DeformerKind::spline:
      FIELD(kSplineOffset, "Spline Offset", spline_offset, -1e6, 1e6, 0);
      FIELD(kBendStart, "Start Limit", start, 0, 1, 0);
      FIELD(kBendEnd, "End Limit", end, 0, 1, 0);
      FIELD(kSplineScale, "Scale", spline_scale, -1e6, 1e6, 1);
      FIELD(kSplineRotation, "Rotate", spline_rotation, -360000, 360000, 0);
      FIELD(kSplineNormalOffset, "Normal Offset", spline_normal_offset, -1e6, 1e6, 0);
      break;
    case DeformerKind::curl:
      FIELD(kCurlCoil, "Coil", curl_coil, 0, 1, 0);
      FIELD(kCurlAmount, "Curl Amount", curl_amount, -1, 1, 0);
      FIELD(kBendStart, "Start Limit", start, 0, 1, 0);
      FIELD(kBendEnd, "End Limit", end, 0, 1, 0);
      FIELD(kCurlOffset, "Range Offset", curl_offset, -256, 256, 0);
      break;
    case DeformerKind::bulge_pinch:
    case DeformerKind::circle_inversion:
      FIELD(kRadialRadius, "Radius", radial_radius, 1e-6, 100, 0);
      FIELD(kRadialCenterX, "Center X", radial_center.x, -10, 10, 0);
      FIELD(kRadialCenterY, "Center Y", radial_center.y, -10, 10, 0);
      if (base.kind == DeformerKind::bulge_pinch) {
        FIELD(kRadialScale, "Scale", radial_scale, 0, 100, 1);
        FIELD(kRadialRotation, "Rotation", radial_rotation, -360000, 360000, 0);
      } else {
        FIELD(kInversionCenterLimit, "Center Limit", inversion_center_limit, .001, 1, 0);
      }
      break;
    case DeformerKind::mobius: {
      constexpr const char* labels[]{"A Real", "A Imaginary", "B Real", "B Imaginary",
                                     "C Real", "C Imaginary", "D Real", "D Imaginary"};
      for (std::size_t i = 0; i < 8; ++i)
        visit(kMobiusProperties[i], labels[i],
              i % 2 ? out.mobius.coefficients[i / 2].y : out.mobius.coefficients[i / 2].x,
              i % 2 ? base.mobius.coefficients[i / 2].y : base.mobius.coefficients[i / 2].x,
              -1000.0, 1000.0, i == 0 || i == 6 ? 1.0 : 0.0);
      FIELD(kMobiusPoleLimit, "Pole Limit", mobius.pole_limit, .001, 1, 0);
      break;
    }
    case DeformerKind::julia:
      FIELD(kJuliaReal, "C Real", julia.constant.x, -2, 2, 0);
      FIELD(kJuliaImaginary, "C Imaginary", julia.constant.y, -2, 2, 0);
      FIELD(kJuliaFalloff, "Falloff", julia.falloff, .05, 4, 0);
      FIELD(kJuliaScale, "Scale", julia.scale, .25, 4, 1);
      FIELD(kJuliaDetail, "Detail", julia.detail, 1, 8, 0);
      break;
    default: break;
  }
#undef FIELD
}

// The authored control that the primary Deformation target drives
// (deformer_field_parameter), so its numeric field offers that target inline.
inline std::string_view deformer_primary_field_property(DeformerKind kind) {
  switch (kind) {
    case DeformerKind::bend: case DeformerKind::twist: return kBendStrength;
    case DeformerKind::wave: return kDeformerAmplitude;
    case DeformerKind::taper: return kDeformerAmount;
    case DeformerKind::stroke_width: return kStrokeWidthScale;
    case DeformerKind::noise: return kNoiseStrength;
    case DeformerKind::inflate: return kInflateAmount;
    case DeformerKind::fit_curve: return kFitCurveStrength;
    case DeformerKind::angle_snap: return kAngleSnapStrength;
    case DeformerKind::circle_inversion: return kInversionStrength;
    case DeformerKind::julia: return kJuliaStrength;
    default: return {};
  }
}

template<class Intent, class Visitor>
void visit_generate_field_parameters(Intent& out, const GenerateModifierIntent& base, Visitor&& visit) {
  if (base.kind == GenerateModifierKind::automata) {
    visit("automata.density", "Seed Density", out.automata.density, base.automata.density, 0.0, 1.0, 0.0);
    visit("automata.probability", "Activity", out.automata.probability, base.automata.probability, 0.0, 1.0, 0.0);
    visit("automata.bias", "State Bias", out.automata.bias, base.automata.bias, -1.0, 1.0, 0.0);
  }
  if (base.kind == GenerateModifierKind::trail) {
#define VECTO_TRAIL_NUMBER(M, L, LOW, HIGH, D) visit("trail." #M, L, out.trail.M, base.trail.M, double(LOW), double(HIGH), 0.0);
#include "vecto/core/trail_numbers.inc"
#undef VECTO_TRAIL_NUMBER
  }
  if (base.kind == GenerateModifierKind::edge_highlight) {
#define VECTO_HIGHLIGHT_NUMBER(M, L, LOW, HIGH, D) \
    visit("highlight." #M, L, out.highlight.M, base.highlight.M, LOW, HIGH, 0.0);
#include "vecto/core/edge_highlight_properties.inc"
#undef VECTO_HIGHLIGHT_NUMBER
  }
  if (is_growth_kind(base.kind)) {
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) \
    if (F && (growth_kind_mask(base.kind) & K)) visit("growth." #M, L, out.growth.M, base.growth.M, double(LOW), double(HIGH), 0.0);
#define VECTO_GROWTH_BOOL(M, L, S, D, K)
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
  }
#define FIELD(ID, LABEL, MEMBER, LOW, HIGH) \
  visit(ID, LABEL, out.MEMBER, base.MEMBER, double(LOW), double(HIGH), 0.0)
  if (base.kind == GenerateModifierKind::morph) {
    FIELD(kMorphProgress, "Progress", morph_progress, 0, 1);
  } else if (base.kind == GenerateModifierKind::grid_split) {
    FIELD(kGridDetail, "Detail", grid_detail, 0, 1);
    FIELD(kGridSplitBias, "Split Bias", grid_split_bias, 0, 1);
    FIELD(kGridSplitProgress, "Split Progress", grid_split_progress, 0, 1);
    FIELD(kGridRandomOffsetY, "Position Y", random_offset.y, -1e9, 1e9);
    FIELD(kGridRandomScaleBias, "Scale Bias", random_scale_bias, -1, 1);
    FIELD(kGridWidth, "Grid Width", grid_width, 1e-6, 1e9);
    FIELD(kGridHeight, "Grid Height", grid_height, 1e-6, 1e9);
    FIELD(kGridColumns, "Columns", columns, 1, 256);
    FIELD(kGridRows, "Rows", rows, 1, 256);
    FIELD(kGridSeed, "Seed", seed, 0, 4294967295.0);
  } else if (base.kind == GenerateModifierKind::puzzle) {
    // Sampled per crossing, edge midpoint or piece center (geometry/puzzle.hpp).
    FIELD("puzzle.jitter", "Jitter", puzzle.jitter, 0, 1);
    FIELD("puzzle.tab_size", "Tab Size", puzzle.tab_size, 0, 1);
    FIELD("puzzle.tab_height", "Tab Height", puzzle.tab_height, 0, 3);
    FIELD("puzzle.tab_variation", "Variation", puzzle.tab_variation, 0, 1);
    FIELD("puzzle.gap", "Gap", puzzle.gap, 0, kPuzzleMaximumDistance);
  } else if (base.kind == GenerateModifierKind::flow_trails) {
    FIELD(kScalarNoiseOctaves, "Noise Detail", trail_noise.octaves, 1, 8);
    FIELD(kScalarNoiseRoughness, "Roughness", trail_noise.roughness, 0, 1);
    FIELD(kFlowSeed, "Seed", trail_seed, 0, 4294967295.0);
    FIELD(kFlowWarpDetail, "Warp Detail", trail_warp_detail, 1, 32);
    FIELD(kFlowProfileStart, "Profile Start", trail_profile[0], 0, 1);
    FIELD(kFlowProfileMiddle, "Profile Middle", trail_profile[1], 0, 1);
    FIELD(kFlowProfileEnd, "Profile End", trail_profile[2], 0, 1);
    FIELD(kScalarNoiseFamily, "Noise Family", trail_noise.family, 0, 16);
  }
#undef FIELD
}

template<class Visitor>
void visit_trim_field_targets(Visitor&& visit) {
  visit("trim.speed", "Speed");
  visit("trim.start_variation", "Start Variation");
  visit("trim.end_variation", "End Variation");
  visit("trim.offset_variation", "Path Offset Variation");
  visit("trim.speed_variation", "Speed Variation");
  visit("trim.iterations", "Iterations");
  visit("trim.seed", "Seed");
  visit(kTrimCountField, "Trim Count");
  visit(kTrimLengthField, "Length Multiplier");
  visit(kTrimSpeedScaleField, "Speed Multiplier");
  visit(kTrimDistribution, "Distribution");
}

inline bool additional_modifier_field_target(const BendIntent& value, std::string_view target) {
  if (auto vector = field_vector_target(target))
    return additional_modifier_field_target(value, vector->x) && additional_modifier_field_target(value, vector->y);
  bool found = false;
  visit_deformer_field_parameters(value, value, [&](auto id, auto, const auto&, auto, auto, auto, auto) {
    found |= id == target;
  });
  return found;
}
inline bool additional_modifier_field_target(const GenerateModifierIntent& value, std::string_view target) {
  if (auto vector = field_vector_target(target))
    return (value.kind == GenerateModifierKind::grid_split && vector->property == "grid.random_offset") ||
        (additional_modifier_field_target(value, vector->x) && additional_modifier_field_target(value, vector->y));
  bool found = false;
  visit_generate_field_parameters(value, value, [&](auto id, auto, const auto&, auto, auto, auto, auto) {
    found |= id == target;
  });
  if (value.kind == GenerateModifierKind::trim)
    visit_trim_field_targets([&](auto id, auto) { found |= id == target; });
  // Transform keeps Scale Y valid while linked, so unlinking restores its layers.
#define VECTO_TRANSFORM_MODIFIER_TARGET(M, L, LOW, HIGH, D) found |= target == "transform_modifier." #M;
  if (value.kind == GenerateModifierKind::transform) { VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_TARGET) }
#undef VECTO_TRANSFORM_MODIFIER_TARGET
  return found;
}

} // namespace vecto::core
