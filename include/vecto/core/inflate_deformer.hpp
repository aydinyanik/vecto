#pragma once
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"

namespace vecto::core {
template<class Intent, class Visitor>
bool visit_inflate_parameter(Intent& intent, std::string_view property, Visitor&& visit) {
  if (intent.kind != DeformerKind::inflate) return false;
  if (property == kInflateStrength) return visit(intent.inflate.strength, 0.0, 100.0);
  if (property == kInflateAmount) return visit(intent.inflate.amount, -10000.0, 10000.0);
  if (property == kInflateArea) return visit(intent.inflate.area, 0.1, 10.0);
  if (property == kInflateTension) return visit(intent.inflate.tension, 0.0, 1.0);
  return false;
}
} // namespace vecto::core
