#include "solved_channel_edits.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>

// The inspector's property and transaction commands over explicit targets (automation).
namespace vecto::core {

ActionResult PropertyCommands::set_target_properties(const std::vector<PropertyEdit> &edits,
                                                     const std::vector<Uuid> &targets, std::string label) {
  if (editor_.session_.transaction)
    return {false, "a separate edit transaction is already active"};
  if (targets.empty())
    return {false, "a selection is required before editing"};
  if (const auto colors = editor_.colors.edit_color_properties(edits, label, &targets)) return *colors;
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  const auto before = editor_.snapshot();
  const auto result = apply_unsolved_edits(editor_, edits, targets);
  if (!result.ok)
    return result;
  if (!editor_.session_.text_edit)
    editor_.push_history(std::move(label), before,
        !editor_.timeline_.auto_key && !edits.empty() && std::ranges::all_of(edits, [](const PropertyEdit& edit) {
          return edit.id == kTransformPositionX || edit.id == kTransformPositionY;
        }) ? targets : std::vector<Uuid>{});
  return result;
}

ActionResult SessionCommands::begin_target_transaction(std::string label, std::vector<Uuid> targets) {
  if (editor_.session_.transaction)
    return {false, "an edit transaction is already active"};
  if (targets.empty())
    return {false, "a selection is required before editing"};
  return open_transaction(std::move(label), std::move(targets));
}

ActionResult HierarchyCommands::delete_nodes(const std::vector<Uuid>& ids) {
  if (ids.empty()) return {false, "select one or more objects to delete"};
  if (editor_.session_.text_edit)
    return {false, "finish text editing before deleting objects"};
  const auto targets = ids;
  // A drawing a clip source still shows stays until the clip no longer needs it.
  if (auto refusal = animation_clip_drawing_delete_refusal(editor_.session_.document, targets); !refusal.empty())
    return {false, std::move(refusal)};
  const auto result = editor_.structural_action(
      "Delete", [&] { return editor_.session_.document.erase_nodes(targets); });
  if (!result.ok) return result;
  // The document names the removed nodes and the ancestors that lost them, so the
  // evaluation above already handled the removal like any other structural edit, and a
  // delete of objects nothing renders keeps the cached frames. Only the removed nodes'
  // own caches go.
  editor_.evaluation_.evaluator().prune_removed(editor_.session_.document);
  return result;
}

} // namespace vecto::core
