#pragma once

#include "vecto/core/editor_types.hpp"

#include <vector>

namespace vecto::core {
class EditorCore;

// True when every edit is a 3D Layer export setting (layer_3d_export.*).
[[nodiscard]] bool layer_3d_export_edits(const std::vector<PropertyEdit>&) noexcept;
// Stores the export settings of the eligible 3D Layer targets. They are not animated: an edit
// always changes the stored value, whatever Auto Key or the current frame. The caller owns the
// history entry, as for every property edit.
[[nodiscard]] ActionResult apply_layer_3d_export_edits(EditorCore&, const std::vector<PropertyEdit>&,
                                                       const std::vector<Uuid>& targets,
                                                       const std::vector<std::vector<Uuid>>* per_edit_targets);
}  // namespace vecto::core
