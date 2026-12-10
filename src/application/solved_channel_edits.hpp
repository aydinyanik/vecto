#pragma once
// Edits that leave Solved Camera channels alone (motion-tracking.md 12.1; WRAP-A fix MJ2): a channel a Solved Camera
// graph shows solved on the evaluated frame (applied_solved_write, solved_camera.hpp) is never written. In a mixed
// selection an edit applies to every other object and to the solved object's other channels; the skipped channels are
// noted once per edit transaction (or command) in the session notice ("Solved Camera position is driven by the solve;
// skipped"), which the status bar shows.
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/editor_types.hpp"

#include <initializer_list>
#include <string_view>
#include <vector>

namespace vecto::core {
class EditorCore;
// EditorCore::apply_edits of `edits` to `targets` without the solved channels. Nothing skipped: exactly apply_edits.
// Every edit of every target skipped: refused with the note.
[[nodiscard]] ActionResult apply_unsolved_edits(EditorCore&, const std::vector<PropertyEdit>& edits, const std::vector<Uuid>& targets);
// Drops from `targets` the objects whose any of `properties` is solved (a move writes them together) and notes it.
void drop_solved_targets(EditorCore&, std::vector<Uuid>& targets, std::initializer_list<std::string_view> properties);
} // namespace vecto::core
