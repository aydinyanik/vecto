#include "property_presentation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/angle_snap_deformer.hpp"
#include "vecto/core/grid_snap_deformer.hpp"
#include "vecto/core/inflate_deformer.hpp"
#include "vecto/core/julia_deformer.hpp"
#include "vecto/core/mobius_deformer.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/spirograph_deformer.hpp"

#include <algorithm>
#include <optional>

namespace vecto::core {
namespace {

struct Number final {
  double minimum{-1'000'000.0};
  double maximum{1'000'000.0};
  int decimals{2};
  double step{1.0};
  std::string_view unit{};
};

// Transform, Point display, Audio clip and Video timing fields.
std::optional<Number> panel_number(std::string_view id) {
  if (id == kTransformScaleX || id == kTransformScaleY || id == "transform.scale.z")
    return Number{.decimals = 3, .step = 0.01};
  if (id == kTransformPositionX || id == kTransformPositionY || id == kTransformRotation ||
      id == kTransformOriginX || id == kTransformOriginY)
    return Number{.decimals = 3};
  if (const auto* spec = spatial_number(id))
    return Number{.minimum = spec->minimum, .maximum = spec->maximum, .decimals = 3};
  if (id == "point_cloud.display_size" || id == "point_generator.display_size")
    return Number{.minimum = 1.0, .maximum = 24.0};
  if (id == "clip.gain") return Number{.minimum = 0.0, .maximum = 4.0, .decimals = 3, .step = 0.05};
  if (id == "video.start") return Number{.decimals = 3, .step = 0.1};
  if (id == "video.in" || id == "video.out") return Number{.minimum = 0.0, .decimals = 3, .step = 0.1};
  return std::nullopt;
}

// Deformer fields, as the deformer Attributes show them.
std::optional<Number> deformer_number(std::string_view id) {
  if (id == kBendStrength) return Number{-100'000.0, 100'000.0, 2, 1.0, " °"};
  if (id == kBendWidth || id == kBendHeight) return Number{0.001, 1'000'000.0, 2};
  if (id == kBendStart || id == kBendEnd) return Number{0.0, 1.0, 4};
  if (id == kDeformerAmplitude) return Number{-1'000'000.0, 1'000'000.0, 2};
  if (id == kDeformerFrequency) return Number{0.0, 10'000.0, 3};
  if (id == kDeformerPhase) return Number{-36'000.0, 36'000.0, 2, 1.0, " °"};
  if (id == kDeformerAmount) return Number{-10'000.0, 10'000.0, 2, 1.0, " %"};
  if (id == kWaveSkew) return Number{-100.0, 100.0, 1, 1.0, " %"};
  if (id == kWaveRoundness || id == kWaveFullness) return Number{0.0, 100.0, 1, 1.0, " %"};
  if (std::ranges::find(kEnvelopeCornerProperties, id) != kEnvelopeCornerProperties.end())
    return Number{-1'000'000.0, 1'000'000.0, 4};  // Normalized cage fractions or Destinations positions
  if (id == kPerspectiveHorizontal || id == kPerspectiveVertical) return Number{-4.0, 4.0, 4};
  if (id == kWarpColumns || id == kWarpRows) return Number{2.0, 16.0, 0};
  if (id == kNoiseStrength) return Number{-1'000'000.0, 1'000'000.0, 3};
  if (id == kNoiseOffset) return Number{-0.5, 0.5, 4};
  if (id == kNoiseAngle) return Number{-36'000.0, 36'000.0, 2};
  if (id == kNoiseIterations) return Number{1.0, 128.0, 0};
  if (id == kSplineOffset) return Number{-10'000.0, 10'000.0, 4};
  if (id == kSplineNormalOffset) return Number{-1'000'000.0, 1'000'000.0, 3};
  if (id == kSplineScale) return Number{-1'000'000.0, 1'000'000.0, 4, 0.1};
  if (id == kSplineRotation) return Number{-360'000.0, 360'000.0, 2, 1.0, " °"};
  if (id == kCurlOffset) return Number{-256.0, 256.0, 4};
  if (id == kCurlCoil) return Number{0.0, 1.0, 4};
  if (id == kCurlAmount) return Number{-1.0, 1.0, 4, 0.01};
  if (id == kRadialCenterX || id == kRadialCenterY) return Number{-10.0, 10.0, 4};
  if (id == kRadialRadius) return Number{0.000001, 100.0, 4};
  if (id == kInversionStrength) return Number{0.0, 1.0, 4};
  if (id == kInversionCenterLimit) return Number{0.001, 1.0, 4};
  if (id == kRadialScale) return Number{0.0, 100.0, 3};
  if (id == kStrokeWidthScale) return Number{0.0, 1000.0, 3, 0.1};
  if (id == kRadialRotation) return Number{-360'000.0, 360'000.0, 2, 1.0, " °"};
  for (std::size_t index = 0; index < kMobiusProperties.size(); ++index)
    if (id == kMobiusProperties[index])
      return Number{index < 8 ? -1000.0 : index == 8 ? 0.0 : 0.001, index < 8 ? 1000.0 : 1.0, 4,
                    index == 9 ? 0.001 : 0.01};
  // Intents are built only for their own ids: each one mints a UUID, and this
  // runs for every numeric property definition.
  std::optional<Number> result;
  for (std::size_t index = 0; index < kJuliaProperties.size(); ++index)
    if (id == kJuliaProperties[index]) {
      BendIntent julia;
      julia.kind = DeformerKind::julia;
      visit_julia_parameter(julia, id, [&](double, double low, double high) {
        result = Number{low, high, 4, index == 5 ? 0.1 : 0.01};
        return true;
      });
    }
  if (result) return result;
  if (id == kSliceExtendDistance) return Number{-1'000'000.0, 1'000'000.0, 2};
  if (id == kFitCurveStrength || id == kFitCurvePreservation) return Number{0.0, 100.0, 2, 1.0, "%"};
  if (id == kFitCurveOffset) return Number{0.0, 1.0, 3, 0.01};
  if (id == kRigBindingInfluence) return Number{0.0, 1.0, 3, 0.01};
  if (id == kRigBindingStartWidth || id == kRigBindingEndWidth) return Number{0.0, 10.0, 3, 0.01};
  if (id == kRigBindingMushAmount) return Number{0.0, 1.0, 3, 0.01};
  if (id == kRigMeshTriangles) return Number{double(kMinimumPuppetTriangles), double(kMaximumPuppetTriangles), 0, 10.0};
  if (id == kRigMeshExpansion) return Number{0.0, kMaximumPuppetExpansion, 2, 0.5};
  if (id == kRigMeshRefinement) return Number{1.0, double(kMaximumPuppetRefinement), 0, 1.0};
  if (id == kRigBindingMushRadius) return Number{kMinimumRigMushRadius, kMaximumRigMushRadius, 1, 1.0};
  if (id == kFitCurveSmoothing) return Number{0.0, 1'000'000.0, 3, 0.1};
  if (id == kSliceExtendBlendWidth || id == kSliceExtendGap || id == kSliceExtendSoftLimit)
    return Number{0.0, 1'000'000.0, 2};
  if (std::ranges::find(kAngleSnapProperties, id) != kAngleSnapProperties.end()) {
    BendIntent angle_snap;
    angle_snap.kind = DeformerKind::angle_snap;
    visit_angle_snap_parameter(angle_snap, id, [&](double, double low, double high) {
      result = Number{low, high, 2, 1.0, id == kAngleSnapStep ? "°" : "%"};
      return true;
    });
  }
  if (std::ranges::find(kGridSnapProperties, id) != kGridSnapProperties.end()) {
    BendIntent grid_snap;
    grid_snap.kind = DeformerKind::grid_snap;
    visit_grid_snap_parameter(grid_snap, id, [&](double, double low, double high) {
      result = Number{low, high, 3};
      return true;
    });
  }
  if (std::ranges::find(kInflateProperties, id) != kInflateProperties.end()) {
    BendIntent inflate;
    inflate.kind = DeformerKind::inflate;
    visit_inflate_parameter(inflate, id, [&](double, double low, double high) {
      result = Number{low, high, 3, id == kInflateStrength || id == kInflateAmount ? 1.0 : 0.01,
                      id == kInflateStrength ? " %" : ""};
      return true;
    });
  }
  if (result) return result;
  if (std::ranges::find(kSpirographProperties, id) != kSpirographProperties.end()) {
    BendIntent spirograph;
    spirograph.kind = DeformerKind::spirograph;
    visit_spirograph_parameter(spirograph, id, [&](double, double low, double high) {
      result = Number{low, high, 2};
      return true;
    });
  }
  return result;
}

}  // namespace

void present_panel_properties(std::vector<PropertyDefinition>& definitions) {
  for (auto& definition : definitions) {
    if (definition.type != PropertyType::number) continue;
    auto number = panel_number(definition.id);
    if (!number) number = deformer_number(definition.id);
    if (!number) continue;
    definition.minimum = number->minimum;
    definition.maximum = number->maximum;
    definition.decimals = number->decimals;
    definition.step = number->step;
    definition.unit = number->unit;
  }
}

}  // namespace vecto::core
