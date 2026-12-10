#pragma once
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"

namespace vecto::core {
// Authored scalar addresses and ranges shared by editing, sampling and storage.
template<class Intent, class Visitor>
bool visit_mobius_parameter(Intent& intent, std::string_view property, Visitor&& visit) {
  if (intent.kind != DeformerKind::mobius) return false;
  for (std::size_t i = 0; i < 8; ++i)
    if (property == kMobiusProperties[i])
      return visit(i % 2 == 0 ? intent.mobius.coefficients[i / 2].x
                              : intent.mobius.coefficients[i / 2].y, -1000.0, 1000.0);
  if (property == kMobiusStrength) return visit(intent.mobius.strength, 0.0, 1.0);
  if (property == kMobiusPoleLimit) return visit(intent.mobius.pole_limit, 0.001, 1.0);
  return false;
}
} // namespace vecto::core
