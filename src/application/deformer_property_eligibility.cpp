#include "deformer_property_eligibility.hpp"
#include "vecto/core/procedural_animation.hpp"

#include <algorithm>

namespace vecto::core {

bool deformer_property_eligible(const BendIntent& bend, std::string_view property) noexcept {
  return
        (property.starts_with(kFitCurvePrefix) &&
         bend.kind == DeformerKind::fit_curve) ||
        (property.starts_with(kSliceExtendPrefix) &&
         bend.kind == DeformerKind::slice_extend) ||
        (property.starts_with(kRigBindingPrefix) &&
         bend.kind == DeformerKind::rig_binding &&
         procedural_animation_base(bend, property)) ||
        (property == kBendAxis || property == kDeformerTargets || property == kNodeEnabled) ||
        ((property == kBendWidth || property == kBendHeight) &&
         bend.kind != DeformerKind::spline) ||
        (property == kStrokeWidthScale &&
         bend.kind == DeformerKind::stroke_width) ||
        ((property == kGridSnapFuse ||
          std::ranges::find(kGridSnapProperties, property) != kGridSnapProperties.end()) &&
                  bend.kind == DeformerKind::grid_snap) ||
        (std::ranges::find(kInflateProperties, property) != kInflateProperties.end() &&
                    bend.kind == DeformerKind::inflate) ||
        (std::ranges::find(kAngleSnapProperties, property) != kAngleSnapProperties.end() &&
                  bend.kind == DeformerKind::angle_snap) ||
        ((property == kDeformerSpaceMode || property.starts_with(kWavePrefix)) &&
         bend.kind == DeformerKind::wave) ||
        ((property == kBendStrength) &&
         (bend.kind == DeformerKind::bend ||
          bend.kind == DeformerKind::twist)) ||
        ((property == kBendMode) &&
         bend.kind == DeformerKind::bend) ||
        ((property == kBendStart || property == kBendEnd) &&
                  (bend.kind == DeformerKind::bend ||
          bend.kind == DeformerKind::spline ||
          bend.kind == DeformerKind::curl)) ||
        ((property == kDeformerAmplitude || property == kDeformerFrequency ||
          property == kDeformerPhase) &&
                  bend.kind == DeformerKind::wave) ||
        ((property == kDeformerAmount) &&
         (bend.kind == DeformerKind::taper ||
          bend.kind == DeformerKind::bulge_pinch)) ||
        ((std::ranges::find(kEnvelopeCornerProperties, property) !=
          kEnvelopeCornerProperties.end() || property == kEnvelopeCoordinateMode || property == kEnvelopeInterpolation) &&
                  bend.kind == DeformerKind::envelope) ||
        ((property == kPerspectiveHorizontal ||
          property == kPerspectiveVertical) &&
                  bend.kind == DeformerKind::perspective) ||
        ((property == kWarpColumns || property == kWarpRows) &&
                  bend.kind == DeformerKind::grid_warp) ||
        ((property == kNoiseStrength ||
          property == kNoiseOffset || property == kNoiseDirection ||
          property == kNoiseAngle || property == kNoiseIterations) &&
                  bend.kind == DeformerKind::noise) ||
        ((property == kSplineReference || property == kSplineRailReference ||
          property == kSplineFitMode || property == kSplineBoundaryMode ||
          property == kSplineOffset || property == kSplineOrient ||
          property == kSplineReverse || property == kSplineStretchToRail ||
          property == kSplineAlignBaseline || property == kSplineScale ||
          property == kSplineRotation || property == kSplineNormalOffset) &&
                  bend.kind == DeformerKind::spline) ||
        ((property == kCurlStartEnabled || property == kCurlEndEnabled ||
          property == kCurlStartFlip || property == kCurlEndFlip ||
          property == kCurlOffset || property == kCurlDistribution ||
          property == kCurlCoil || property == kCurlAmount || property == kCurlConnectedNetwork) &&
                  bend.kind == DeformerKind::curl) ||
        ((property == kRadialCenterX || property == kRadialCenterY ||
          property == kRadialRadius) &&
         (bend.kind == DeformerKind::bulge_pinch ||
          bend.kind == DeformerKind::circle_inversion)) ||
        ((property == kRadialScale || property == kRadialRotation) &&
                  bend.kind == DeformerKind::bulge_pinch) ||
        ((property == kInversionStrength || property == kInversionCenterLimit) &&
                  bend.kind == DeformerKind::circle_inversion) ||
        (std::ranges::find(kMobiusProperties, property) != kMobiusProperties.end() &&
                  bend.kind == DeformerKind::mobius) ||
        (std::ranges::find(kJuliaProperties, property) != kJuliaProperties.end() &&
                  bend.kind == DeformerKind::julia) ||
        ((property == kSpirographRotatingPen || property == kSpirographAlignment ||
          std::ranges::find(kSpirographProperties, property) != kSpirographProperties.end()) &&
                  bend.kind == DeformerKind::spirograph);
}

}  // namespace vecto::core
