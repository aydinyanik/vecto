#pragma once

#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"

#include <cmath>

namespace vecto::core {

template<class Intent, class Visitor>
bool visit_grid_snap_parameter(Intent& intent, std::string_view property, Visitor&& visit) {
  if (intent.kind != DeformerKind::grid_snap) return false;
  if (property == kGridSnapSpacingX) return visit(intent.grid_snap_spacing.x, .001, 1e6);
  if (property == kGridSnapSpacingY) return visit(intent.grid_snap_spacing.y, .001, 1e6);
  if (property == kGridSnapOffsetX) return visit(intent.grid_snap_offset.x, -1e6, 1e6);
  if (property == kGridSnapOffsetY) return visit(intent.grid_snap_offset.y, -1e6, 1e6);
  return false;
}

// All coordinates are modifier-local; ties round away from the grid origin.
[[nodiscard]] inline Point grid_snap_point(Point point, const BendIntent& intent) noexcept {
  const auto axis = [](double value, double spacing, double offset) {
    return offset + std::round((value - offset) / spacing) * spacing;
  };
  return {axis(point.x, intent.grid_snap_spacing.x, intent.grid_snap_offset.x),
          axis(point.y, intent.grid_snap_spacing.y, intent.grid_snap_offset.y)};
}

}  // namespace vecto::core
