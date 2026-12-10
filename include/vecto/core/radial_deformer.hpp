#pragma once
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"

namespace vecto::core {
// Center and radius are normalized in the modifier-local cage. Radius uses its
// shorter extent, so a rectangular cage still defines a circular guide.
template<class Intent, class Visitor>
bool visit_radial_parameter(Intent& intent, std::string_view property, Visitor&& visit) {
  if (intent.kind != DeformerKind::bulge_pinch &&
      intent.kind != DeformerKind::circle_inversion) return false;
  if (property == kRadialCenterX) return visit(intent.radial_center.x, -10.0, 10.0);
  if (property == kRadialCenterY) return visit(intent.radial_center.y, -10.0, 10.0);
  if (property == kRadialRadius) return visit(intent.radial_radius, 0.000001, 100.0);
  if (intent.kind == DeformerKind::circle_inversion) {
    if (property == kInversionStrength) return visit(intent.inversion_strength, 0.0, 1.0);
    if (property == kInversionCenterLimit) return visit(intent.inversion_center_limit, 0.001, 1.0);
    return false;
  }
  if (property == kRadialScale) return visit(intent.radial_scale, 0.0, 100.0);
  if (property == kRadialRotation) return visit(intent.radial_rotation, -360000.0, 360000.0);
  return false;
}
} // namespace vecto::core
