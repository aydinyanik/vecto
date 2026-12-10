#include "vecto/core/property_definitions.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"
#include "primitive_property_kinds.hpp"

namespace vecto::core {
bool primitive_discrete_property(std::string_view property) noexcept {
  return property == kPrimitiveDoubleSided || property == kPrimitiveGridSpacingMode ||
      property == kPrimitiveGridSpacingLinked || property == kPrimitiveGridVerticalLines ||
      property == kPrimitiveGridHorizontalLines;
}
bool primitive_property_visible(const PrimitiveIntent& primitive, std::string_view property) noexcept {
  if (!primitive_has_property(primitive, property)) return false;
  if (primitive.kind == PrimitiveKind::barcode) return barcode_property_visible(property, primitive.barcode.read());
  if (primitive.kind == PrimitiveKind::qr_code) return qr_code_property_visible(property, primitive.qr_code.type);
  if (primitive.kind == PrimitiveKind::pattern_grid) return pattern_grid_property_visible(property, primitive.pattern_grid);
  return true;
}
// Native eligibility and labels are shared by inspector editing and graph nodes.
bool primitive_has_property(const PrimitiveIntent& primitive, std::string_view property) noexcept {
  if (barcode_property(property)) return primitive.kind == PrimitiveKind::barcode;
  if (qr_code_property(property)) return primitive.kind == PrimitiveKind::qr_code;
  if (pattern_grid_property(property)) return primitive.kind == PrimitiveKind::pattern_grid;
  return primitive_kind_in(primitive_property_kinds(property), primitive.kind);
}
std::string_view primitive_property_label(const PrimitiveIntent& primitive, std::string_view id, std::string_view fallback) noexcept {
  if (primitive.kind == PrimitiveKind::barcode && barcode_property(id)) {
    return barcode_property_label(id, primitive.barcode.read());
  }
  switch (primitive.kind) {
    case PrimitiveKind::rose: case PrimitiveKind::maurer_rose:
      if (id == kPrimitiveStartAngle) return "Rotation";
      break;
    case PrimitiveKind::tetromino:
      if (id == kPrimitiveCornerRadius) return "Rounding";
      break;
    case PrimitiveKind::speech_bubble:
      if (id == kPrimitiveCornerRadius) return "Body Rounding";
      if (id == kPrimitiveSkew) return "Tail Base Offset";
      if (id == kPrimitiveStartAngle) return "Tail Target X";
      if (id == kPrimitiveTopWidth) return "Tail Width";
      if (id == kPrimitiveHeadLength) return "Tail Length";
      break;
    case PrimitiveKind::heart:
      if (id == kPrimitiveInnerRadius) return "Notch Depth";
      if (id == kPrimitiveCornerRadius) return "Tip Rounding";
      break;
    case PrimitiveKind::cloud:
      if (id == kPrimitivePointCount) return "Lobes";
      if (id == kPrimitiveInnerRadius) return "Irregularity";
      if (id == kPrimitiveCornerRadius) return "Smoothing";
      break;
    case PrimitiveKind::crescent:
      if (id == kPrimitiveRadius) return "Outer Radius";
      if (id == kPrimitiveInnerRadius) return "Cutout Radius";
      if (id == kPrimitiveSkew) return "Cutout Offset";
      break;
    case PrimitiveKind::teardrop:
      if (id == kPrimitiveSkew) return "Tip Offset";
      if (id == kPrimitiveCornerRadius) return "Tip Rounding";
      break;
    default: break;
  }
  return fallback;
}
}
