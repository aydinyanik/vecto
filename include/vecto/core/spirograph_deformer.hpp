#pragma once
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"

namespace vecto::core {
template<class Intent, class Visitor>
bool visit_spirograph_parameter(Intent& intent, std::string_view property, Visitor&& visit) {
  if (intent.kind != DeformerKind::spirograph) return false;
  auto& value = intent.spirograph;
  if (property == kSpirographTravelLength) return visit(value.travel_length, 0.0, 1000000.0);
  if (property == kSpirographCycleLength) return visit(value.cycle_length, 0.01, 1000000.0);
  if (property == kSpirographAmplitude) return visit(value.amplitude, 0.0, 100000.0);
  if (property == kSpirographPathOffset) return visit(value.path_offset, -100000.0, 100000.0);
  return false;
}
} // namespace vecto::core
