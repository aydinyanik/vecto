#pragma once
// Inspector edits of solid tag (solid.*), shadow catcher (plane.*), area light (area_light.*),
// layer path tracer (layer_3d.*, owned by selected Groups) and Mask object (mask.*; a linked
// Mask's shared settings edit its master) properties, dispatched from EditorCore::apply_edits.
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"

#include <vector>

namespace vecto::core {

class EditorCore;

// Whether every edit addresses one of these properties.
[[nodiscard]] bool solid_property_edits(const std::vector<PropertyEdit>& edits) noexcept;
// Applies the edits to the targets that carry the edited tag or plane, atomically. Each value
// goes through the property's descriptor: an enabled track (or Auto Key) gets a key
// at the current frame and leaves the authored base unchanged; otherwise the base
// changes, also under a disabled track. Relative number edits start from the shown
// (sampled) value. Callers own history and transactions.
[[nodiscard]] ActionResult apply_solid_property_edits(EditorCore& editor, const std::vector<PropertyEdit>& edits,
                                                      const std::vector<Uuid>& targets,
                                                      const std::vector<std::vector<Uuid>>* per_edit_targets = nullptr);

}  // namespace vecto::core
