#pragma once

#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"

#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <string_view>

namespace vecto::core {

static_assert(std::size(kPrimitiveTypes) <= 64, "primitive kind masks hold one bit per kind");

// The primitive kinds that carry a shape channel, one bit per PrimitiveKind; 0
// for other ids, including the QR Code and Pattern Grid spec tables, which gate
// themselves. Inspector and graph eligibility, animation and serialization share it.
[[nodiscard]] constexpr std::uint64_t primitive_property_kinds(std::string_view property) noexcept {
  using K = PrimitiveKind;
  const auto of = [](std::initializer_list<K> kinds) {
    std::uint64_t mask{};
    for (const auto kind : kinds) mask |= std::uint64_t{1} << static_cast<unsigned>(kind);
    return mask;
  };
  if (property == kPrimitiveSize || property == kPrimitiveTetrominoShape) return of({K::tetromino});
  if (property == kPrimitiveWidth || property == kPrimitiveHeight)
    return of({K::rectangle, K::circle, K::arrow, K::capsule, K::cross, K::trapezoid, K::parallelogram, K::speech_bubble,
               K::heart, K::cloud, K::teardrop, K::lissajous, K::fractal_curve, K::pattern_grid, K::grid}) |
        (property == kPrimitiveWidth ? of({K::line}) : std::uint64_t{0});
  if (property == kPrimitiveRadius)
    return of({K::hypocycloid, K::rose, K::maurer_rose, K::arc, K::pie, K::star, K::polygon, K::donut,
               K::spiral, K::gear, K::crescent});
  if (property == kPrimitiveInnerRadius)
    return of({K::star, K::donut, K::spiral, K::gear, K::heart, K::cloud, K::crescent});
  if (property == kPrimitiveStartAngle)
    return of({K::arc, K::pie, K::speech_bubble, K::rose, K::maurer_rose});
  if (property == kPrimitiveSweepAngle) return of({K::arc, K::pie, K::spiral});
  if (property == kPrimitiveRoseNumerator || property == kPrimitiveRoseDenominator) return of({K::rose});
  if (property == kPrimitiveMaurerRoseN || property == kPrimitiveMaurerRoseD) return of({K::maurer_rose});
  if (property == kPrimitiveLissajousFrequencyX || property == kPrimitiveLissajousFrequencyY ||
      property == kPrimitiveLissajousPhase)
    return of({K::lissajous});
  if (property == kPrimitiveHypocycloidCusps || property == kPrimitiveHypocycloidLevels ||
      property == kPrimitiveHypocycloidPhase)
    return of({K::hypocycloid});
  if (property == kPrimitiveFractalAlgorithm || property == kPrimitiveFractalOrder) return of({K::fractal_curve});
  if (property == kPrimitivePointCount) return of({K::star, K::polygon, K::gear, K::cloud});
  if (property == kPrimitiveCornerRadius)
    return of({K::rectangle, K::fractal_curve, K::tetromino, K::star, K::polygon, K::arrow, K::capsule, K::cross, K::gear,
               K::trapezoid, K::parallelogram, K::speech_bubble, K::heart, K::cloud, K::teardrop});
  if (property == kPrimitiveInnerCornerRadius) return of({K::star});
  if (property == kPrimitiveThickness) return of({K::arrow, K::cross});
  if (property == kPrimitiveDoubleSided) return of({K::arrow});
  if (property == kPrimitiveHeadLength) return of({K::arrow, K::speech_bubble});
  if (property == kPrimitiveHoleRadius) return of({K::gear});
  if (property == kPrimitiveTopWidth) return of({K::trapezoid, K::speech_bubble});
  if (property == kPrimitiveSkew) return of({K::parallelogram, K::speech_bubble, K::crescent, K::teardrop});
  if (property == kPrimitiveSeed) return of({K::cloud, K::grid});
  if (property == kPrimitiveMaterialDisplacementScale || property == kPrimitiveMaterialDisplacementMidlevel)
    return of({K::material});
  if (property == kPrimitiveGridXSegments || property == kPrimitiveGridYSegments ||
      property == kPrimitiveGridSpacingX || property == kPrimitiveGridSpacingY ||
      property == kPrimitiveGridSpacingMode || property == kPrimitiveGridSpacingLinked ||
      property == kPrimitiveGridVerticalLines || property == kPrimitiveGridHorizontalLines ||
      property == kPrimitiveGridRandomOffsetX || property == kPrimitiveGridRandomOffsetY ||
      property == kPrimitiveGridRandomScale || property == kPrimitiveGridRandomScaleBias ||
      property == kPrimitiveGridRandomRotation)
    return of({K::grid});
  return 0;
}

[[nodiscard]] constexpr bool primitive_kind_in(std::uint64_t kinds, PrimitiveKind kind) noexcept {
  return (kinds >> static_cast<unsigned>(kind)) & 1U;
}

}  // namespace vecto::core
