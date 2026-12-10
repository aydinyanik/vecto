#pragma once
// Keep Children in Place (Move/Rotate/Scale tool option, docs/workflows/c4d-hierarchy.md):
// a canvas transform gesture moves the selected objects while their unselected direct children
// keep their gesture-start world placement. Grandchildren follow their held parents unchanged.
#include "vecto/core/action_result.hpp"

namespace vecto::core {
class EditorCore;

// Records the held children of the active transaction's hierarchy roots from its `before`
// document, sampled at the current frame. Replaces any earlier record.
void capture_held_children(EditorCore& editor);

// After a streamed edit of the roots: writes each held child's local position, rotation and
// scale so it lands back on its recorded world placement. The writes go through the ordinary
// property path, so keys, Auto Key, disabled tracks and undo behave like any other edit.
// Locked and solved children are left to follow. Success when nothing is held.
[[nodiscard]] ActionResult keep_held_children_in_place(EditorCore& editor);
} // namespace vecto::core
