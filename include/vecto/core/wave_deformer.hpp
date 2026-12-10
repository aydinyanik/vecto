#pragma once
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"

namespace vecto::core {
// The Wave deformer's numeric profile settings (percentages) and their ranges.
template<class Intent, class Visitor>
bool visit_wave_parameter(Intent& intent, std::string_view property, Visitor&& visit) {
  if (intent.kind != DeformerKind::wave) return false;
  if (property == kWaveSkew) return visit(intent.wave.skew, -100.0, 100.0);
  if (property == kWaveRoundness) return visit(intent.wave.roundness, 0.0, 100.0);
  if (property == kWaveFullness) return visit(intent.wave.fullness, 0.0, 100.0);
  return false;
}
} // namespace vecto::core
