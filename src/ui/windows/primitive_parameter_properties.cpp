#include "primitive_parameter_properties.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::ui::windows {

std::optional<std::string_view> primitive_parameter_property(
    core::PrimitiveKind kind, std::size_t index) noexcept {
  using namespace core;
  const auto at = [index](const auto& ids) -> std::optional<std::string_view> {
    return index < ids.size() ? std::optional<std::string_view>{ids[index]} : std::nullopt;
  };
  switch (kind) {
    case PrimitiveKind::rectangle: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
                                       kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::qr_code: {
      static constexpr std::array<std::string_view, 1> ids{"primitive.qr.size"}; return at(ids);
    }
    case PrimitiveKind::background:
    case PrimitiveKind::material:
    case PrimitiveKind::barcode:
    case PrimitiveKind::parametric_3d: return std::nullopt;
    case PrimitiveKind::pattern_grid: {
      static constexpr std::array<std::string_view, 3> ids{kPrimitiveWidth, kPrimitiveHeight,
          "primitive.pattern.rotation"}; return at(ids);
    }
    case PrimitiveKind::fractal_curve: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
          kPrimitiveFractalOrder, kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::hypocycloid: {
      static constexpr std::array ids{kPrimitiveRadius, kPrimitiveHypocycloidCusps,
          kPrimitiveHypocycloidLevels, kPrimitiveHypocycloidPhase}; return at(ids);
    }
    case PrimitiveKind::lissajous: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
          kPrimitiveLissajousFrequencyX, kPrimitiveLissajousFrequencyY,
          kPrimitiveLissajousPhase}; return at(ids);
    }
    case PrimitiveKind::rose: {
      static constexpr std::array ids{kPrimitiveRadius, kPrimitiveRoseNumerator,
          kPrimitiveRoseDenominator, kPrimitiveStartAngle}; return at(ids);
    }
    case PrimitiveKind::maurer_rose: {
      static constexpr std::array ids{kPrimitiveRadius, kPrimitiveMaurerRoseN,
          kPrimitiveMaurerRoseD, kPrimitiveStartAngle}; return at(ids);
    }
    case PrimitiveKind::circle: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight}; return at(ids);
    }
    case PrimitiveKind::arc:
    case PrimitiveKind::pie: {
      static constexpr std::array ids{kPrimitiveRadius, kPrimitiveStartAngle,
                                       kPrimitiveSweepAngle}; return at(ids);
    }
    case PrimitiveKind::star: {
      static constexpr std::array ids{kPrimitivePointCount, kPrimitiveRadius,
          kPrimitiveInnerRadius, kPrimitiveCornerRadius, kPrimitiveInnerCornerRadius};
      return at(ids);
    }
    case PrimitiveKind::polygon: {
      static constexpr std::array ids{kPrimitivePointCount, kPrimitiveRadius,
                                       kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::donut: {
      static constexpr std::array ids{kPrimitiveRadius, kPrimitiveInnerRadius}; return at(ids);
    }
    case PrimitiveKind::line: {
      static constexpr std::array ids{kPrimitiveWidth}; return at(ids);
    }
    case PrimitiveKind::arrow: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
          kPrimitiveThickness, kPrimitiveHeadLength, kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::capsule: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
                                       kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::cross: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
          kPrimitiveThickness, kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::spiral: {
      static constexpr std::array ids{kPrimitiveRadius, kPrimitiveInnerRadius,
                                       kPrimitiveSweepAngle}; return at(ids);
    }
    case PrimitiveKind::gear: {
      static constexpr std::array ids{kPrimitiveRadius, kPrimitiveInnerRadius,
          kPrimitiveHoleRadius, kPrimitiveCornerRadius, kPrimitivePointCount}; return at(ids);
    }
    case PrimitiveKind::trapezoid: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
          kPrimitiveTopWidth, kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::parallelogram: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
          kPrimitiveSkew, kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::speech_bubble: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
          kPrimitiveCornerRadius, kPrimitiveSkew, kPrimitiveTopWidth,
          kPrimitiveStartAngle, kPrimitiveHeadLength}; return at(ids);
    }
    case PrimitiveKind::heart: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
          kPrimitiveInnerRadius, kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::cloud: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
          kPrimitivePointCount, kPrimitiveInnerRadius, kPrimitiveCornerRadius,
          kPrimitiveSeed}; return at(ids);
    }
    case PrimitiveKind::crescent: {
      static constexpr std::array ids{kPrimitiveRadius, kPrimitiveInnerRadius,
                                       kPrimitiveSkew}; return at(ids);
    }
    case PrimitiveKind::teardrop: {
      static constexpr std::array ids{kPrimitiveWidth, kPrimitiveHeight,
          kPrimitiveSkew, kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::tetromino: {
      static constexpr std::array ids{kPrimitiveSize, kPrimitiveCornerRadius}; return at(ids);
    }
    case PrimitiveKind::grid: {
      static constexpr std::array ids{kPrimitiveGridSpacingX,
          kPrimitiveGridSpacingY, kPrimitiveGridXSegments,
          kPrimitiveGridYSegments}; return at(ids);
    }
  }
  return std::nullopt;
}

std::vector<std::string_view> primitive_handle_properties(
    core::PrimitiveKind kind, std::size_t index) {
  using namespace core;
  if (kind == PrimitiveKind::circle && index == 2)
    return {kPrimitiveWidth, kPrimitiveHeight};
  if (kind == PrimitiveKind::speech_bubble && (index == 3 || index == 4))
    return {kPrimitiveSkew, kPrimitiveTopWidth};
  if (kind == PrimitiveKind::speech_bubble && index == 5)
    return {kPrimitiveStartAngle, kPrimitiveHeadLength};
  if (kind == PrimitiveKind::star && index < 5) index = (index + 1) % 5;
  if (kind == PrimitiveKind::polygon && index < 3) index = (index + 1) % 3;
  if (const auto property = primitive_parameter_property(kind, index)) return {*property};
  return {};
}

}  // namespace vecto::ui::windows
