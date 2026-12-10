#pragma once

#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"

namespace vecto::core {

template<class Intent, class Visitor>
bool visit_angle_snap_parameter(Intent& intent, std::string_view property, Visitor&& visit) {
  if (intent.kind != DeformerKind::angle_snap) return false;
  if (property == kAngleSnapStep) return visit(intent.angle_snap_step, .1, 90.0);
  if (property == kAngleSnapStrength) return visit(intent.angle_snap_strength, 0.0, 100.0);
  return false;
}

}  // namespace vecto::core
