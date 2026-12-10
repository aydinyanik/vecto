#include "cloner_inspector_layout.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/document.hpp"

namespace vecto::ui::windows {

void order_cloner_properties(std::vector<core::PropertyDescriptor>& properties) {
  using namespace core;
  // A single order keeps related fields together even for mixed distributions.
  static constexpr std::string_view order[]{
      kNodeEnabled, kClonerDistribution, kClonerPathReference, kClonerPointCloudReference,
      kClonerAreaShape, kClonerAreaReference, kClonerRadialPattern,
      kClonerAreaWidth, kClonerAreaHeight, kClonerAreaInnerRadius,
      kClonerAreaPlacement, kClonerGridCountX, kClonerGridCountY, kClonerGridCountZ,
      kClonerAreaAmount, kClonerAreaCount, kClonerAreaDensity,
      kClonerGridSpacingMode, kClonerGridSpacingX, kClonerGridSpacingY, kClonerGridSpacingZ,
      kClonerAreaSpacingX, kClonerAreaSpacingY, kClonerGridAnchor, kClonerAreaSeed,
      kClonerRadialCount, kClonerRadialLinkedRadii, kClonerRadialRadius, kClonerRadialRadiusY,
      kClonerRadialStartAngle, kClonerRadialEndAngle, kClonerRadialAvoidDuplicate,
      kClonerSpiralAngle, kClonerSpiralInnerRadius, kClonerSpiralEqualArea, kClonerRadialSingle,
      kClonerPathMethod, kClonerPathCount, kClonerPathStep, kClonerPathContour,
      kClonerPathRangeScope, kClonerPathPerSegment, kClonerPathStart, kClonerPathEnd, kClonerPathSingle,
      kClonerPointCloudDensity, kClonerPointCloudSeed,
      kClonerGridWrapOffsets, kClonerGridOddRowX, kClonerGridEvenRowX,
      kClonerAreaOddRowOffset, kClonerAreaEvenRowOffset, kClonerGridOddColumnY, kClonerGridEvenColumnY,
      kClonerAreaPhaseX, kClonerAreaPhaseY,
      kClonerRadialPhase, kClonerRadialVariation, kClonerRadialNormalOffset, kClonerRadialSeed,
      kClonerPathAlongOffset, kClonerPathVariation, kClonerPathNormalOffset,
      kClonerPathSpeed, kClonerPathSpeedVariation, kClonerPathLoop, kClonerPathSeed,
      kClonerRadialOrientation, kClonerRadialAlign, kClonerRadialFlip,
      kClonerPathOrientation, kClonerPathReverse, kClonerPointCloudUseRotation,
      kClonerRowsCount, kClonerRowsSpacing, kClonerRowsWrap,
      kClonerRowsOddAlong, kClonerRowsEvenAlong, kClonerRowsOddAcross, kClonerRowsEvenAcross,
      kClonerGridXStepPositionX, kClonerGridXStepPositionY, kClonerGridXStepPositionZ,
      kClonerGridXStepRotationX, kClonerGridXStepRotationY, kClonerGridXStepRotation,
      kClonerGridXStepScaleX, kClonerGridXStepScaleY, kClonerGridXStepScaleZ,
      kClonerGridYStepPositionX, kClonerGridYStepPositionY, kClonerGridYStepPositionZ,
      kClonerGridYStepRotationX, kClonerGridYStepRotationY, kClonerGridYStepRotation,
      kClonerGridYStepScaleX, kClonerGridYStepScaleY, kClonerGridYStepScaleZ,
      kClonerGridZStepPositionX, kClonerGridZStepPositionY, kClonerGridZStepPositionZ,
      kClonerGridZStepRotationX, kClonerGridZStepRotationY, kClonerGridZStepRotation,
      kClonerGridZStepScaleX, kClonerGridZStepScaleY, kClonerGridZStepScaleZ,
      kClonerSourceMode, kClonerSourceSeed, kClonerResetCoordinates,
      kClonerPositionX, kClonerPositionY, kClonerPositionZ,
      kClonerRotationX, kClonerRotationY, kClonerRotation,
      kClonerScaleX, kClonerScaleY, kClonerScaleZ,
      kClonerUseBaseline, "cloner.transform.value", "cloner.transform.opacity", "cloner.transform.color",
      kClonerAppearanceScope, kGenerateDrawOrder, kGenerateDrawOrderSeed, kClonerViewportDisplay, kClonerShowIndices, kClonerShowReference};
  std::ranges::stable_sort(properties, {}, [](const auto& property) {
    return std::ranges::find(order, std::string_view{property.id}) - std::begin(order);
  });
}

}  // namespace vecto::ui::windows
