#include "vecto/core/editor_core.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "layer_3d_authoring.hpp"
#include <algorithm>

namespace vecto::core {
bool HierarchyCommands::selection_has_releasable_modifiers() const {
  return editor_.session_.document_open && !editor_.session_.transaction && !editor_.session_.text_edit &&
      std::ranges::any_of(editor_.session_.selection.ordered, [&](const auto& id) { return editor_.session_.document.hierarchy.is_releasable_modifier(id); });
}
bool HierarchyCommands::selection_release_has_animation() const {
  return selection_has_releasable_modifiers() && editor_.session_.document.hierarchy.release_has_animation(editor_.session_.selection.ordered);
}
ActionResult HierarchyCommands::release_selected_modifiers(bool preserve_animation) {
  if (!selection_has_releasable_modifiers()) return {false, "Select a releasable object and finish the active edit first"};
  editor_.motion.end_motion_audition();
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  std::vector<Uuid> promoted;
  if (!candidate.hierarchy.release_modifiers(editor_.session_.selection.ordered, preserve_animation, editor_.timeline_.current_frame, &promoted))
    return {false, "Release rejected: locked, referenced, physics-driven or invalid hierarchy/transform"};
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, promoted);
  if (const auto result = Layer3DAuthoring(*this).apply(candidate, normalization); !result.ok) return result;
  editor_.session_.document = std::move(candidate);
  for (const auto& id : editor_.session_.selection.ordered)
    if (editor_.session_.document.contains_node(id) && std::ranges::find(promoted, id) == promoted.end()) promoted.push_back(id);
  editor_.session_.selection.ordered = std::move(promoted);
  editor_.repair_selection();
  std::erase_if(editor_.timeline_.timeline_selection.tracks, [&](const auto& id) { return !editor_.session_.document.find_container_animation_track(id); });
  std::erase_if(editor_.timeline_.timeline_selection.keys, [&](const auto& ref) { return !editor_.session_.document.find_container_animation_track(ref.track); });
  if (editor_.timeline_.timeline_selection.primary_key && !editor_.session_.document.find_container_animation_track(editor_.timeline_.timeline_selection.primary_key->track))
    editor_.timeline_.timeline_selection.primary_key.reset();
  editor_.evaluate();
  editor_.push_history(preserve_animation ? "Release (Preserve Animation)" : "Release (Drop Animation)", before);
  return {true, {}};
}
} // namespace vecto::core
