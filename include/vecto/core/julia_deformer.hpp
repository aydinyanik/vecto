#pragma once
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"

namespace vecto::core {
// One scalar/range binding for authored edits, animation samples and persistence.
template<class Intent, class Visitor>
bool visit_julia_parameter(Intent& intent, std::string_view property, Visitor&& visit) {
  if (intent.kind != DeformerKind::julia) return false;
  auto& value = intent.julia;
  if (property == kJuliaReal) return visit(value.constant.x, -2.0, 2.0);
  if (property == kJuliaImaginary) return visit(value.constant.y, -2.0, 2.0);
  if (property == kJuliaStrength) return visit(value.strength, -1.0, 1.0);
  if (property == kJuliaFalloff) return visit(value.falloff, 0.05, 4.0);
  if (property == kJuliaScale) return visit(value.scale, 0.25, 4.0);
  if (property == kJuliaDetail) return visit(value.detail, 1.0, 8.0);
  return false;
}
} // namespace vecto::core
