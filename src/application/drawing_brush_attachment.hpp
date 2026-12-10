#pragma once
// Pen and Pencil attach the active drawing brush to a newly created path in the
// same candidate document, so creation and brush stay one atomic history step.
#include "vecto/core/brush_properties.hpp"
#include "vecto/core/document.hpp"

namespace vecto::core {

// Applies the brush to the path's last base Stroke entry, adding one when absent.
[[nodiscard]] inline bool attach_drawing_brush(Document& candidate, const Uuid& owner,
                                               const AppearanceEntry& brush) {
  const AppearanceTarget target{AppearanceOwnerKind::base, owner};
  const auto* entries = candidate.appearance.appearance_entries(target);
  Uuid stroke;
  if (entries) for (const auto& entry : *entries)
    if (entry.kind == AppearanceEntryKind::stroke) stroke = entry.id;
  if (stroke.text().empty()) stroke = candidate.appearance.add_appearance_entry(target, AppearanceEntryKind::stroke);
  return !stroke.text().empty() &&
      candidate.appearance.set_appearance_properties({{target, stroke}}, brush_properties(brush));
}

}  // namespace vecto::core
