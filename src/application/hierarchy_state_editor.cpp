#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"

namespace vecto::core {
bool HierarchyCommands::hierarchy_state_stroke_active() const noexcept {
  return editor_.session_.transaction && editor_.session_.transaction->hierarchy_stroke.has_value();
}

ActionResult HierarchyCommands::begin_hierarchy_state_stroke(
    const Uuid& initial, HierarchyStateControl control) {
  if (editor_.session_.transaction) return {false, "An edit transaction is already active"};
  if (editor_.session_.text_edit) return {false, "Finish text editing before painting object states"};
  if (!editor_.session_.document.object_of(initial)) return {false, "State strokes require an object row"};
  Transaction::HierarchyStroke stroke{control};
  std::string label;
  switch (control) {
    case HierarchyStateControl::enabled:
      stroke.enabled = !editor_.session.evaluated_document().enabled_of(initial).value_or(true);
      label = stroke.enabled ? "Enable Objects" : "Disable Objects";
      break;
    case HierarchyStateControl::visibility: {
      const auto value = editor_.session.evaluated_document().visibility_of(initial).value_or(Visibility::inherit);
      stroke.visibility = value == Visibility::inherit ? Visibility::on :
          value == Visibility::on ? Visibility::off : Visibility::inherit;
      label = "Paint Object Visibility";
      break;
    }
    case HierarchyStateControl::locks:
      if (!editor_.session_.document.locks_of(initial).value_or(LockScopes{}).edit_locked())
        stroke.locks.set(LockScope::full_branch, true);
      label = stroke.locks.bits ? "Lock Objects" : "Unlock Objects";
      break;
    default: return {false, "Unsupported hierarchy state control"};
  }
  editor_.session_.transaction = Transaction{std::move(label), editor_.snapshot(), {}, std::nullopt};
  editor_.session_.transaction->hierarchy_stroke = stroke;
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  const auto result = stream_hierarchy_state_stroke({initial});
  if (!result.ok) (void)editor_.session.cancel_transaction();
  return result;
}

ActionResult HierarchyCommands::stream_hierarchy_state_stroke(const std::vector<Uuid>& ids) {
  if (!editor_.session_.transaction || !editor_.session_.transaction->hierarchy_stroke)
    return {false, "No hierarchy state stroke is active"};
  const auto& stroke = *editor_.session_.transaction->hierarchy_stroke;
  const auto& document = editor_.session_.document;
  const auto property = stroke.control == HierarchyStateControl::enabled
      ? kNodeEnabled : kNodeVisibility;
  std::vector<Uuid> targets;
  targets.reserve(ids.size());
  for (const auto& id : ids) {
    // Tags and artboards are not ordinary VectoObjectIntent targets.
    if (!editor_.session_.document.object_of(id)) continue;
    const auto* track = stroke.control == HierarchyStateControl::locks
        ? nullptr : document.find_container_animation_track(id, property);
    const auto& current = track && track->enabled ? editor_.session.evaluated_document() : document;
    const bool differs = stroke.control == HierarchyStateControl::enabled
        ? current.enabled_of(id).value() != stroke.enabled
        : stroke.control == HierarchyStateControl::visibility
            ? current.visibility_of(id).value() != stroke.visibility
            : (document.locks_of(id).value().bits & kEditLockBits) != (stroke.locks.bits & kEditLockBits);
    if (differs) targets.push_back(id);
  }
  if (targets.empty()) return {true, {}};
  if (stroke.control != HierarchyStateControl::locks)
    for (const auto& id : targets)
      if (auto refusal = selected_layer_channel_refusal(editor_.session_.document, id,
              stroke.control == HierarchyStateControl::enabled ? kNodeEnabled : kNodeVisibility); !refusal.empty())
        return {false, std::move(refusal)};
  // The lock column paints edit locks only; each target keeps its Protect Alpha.
  const auto set_edit_locks = [&] {
    bool any = false;
    for (const auto& id : targets) {
      auto locks = editor_.session_.document.locks_of(id).value_or(LockScopes{});
      locks.bits = static_cast<std::uint8_t>((locks.bits & ~kEditLockBits) | (stroke.locks.bits & kEditLockBits));
      any |= editor_.session_.document.set_locks({id}, locks);
    }
    return any;
  };
  if (stroke.control == HierarchyStateControl::locks) {
    if (!set_edit_locks()) return {false, "Object state edit was rejected"};
  } else {
    // Keep the ordinary enable command's eligibility checks before authoring keys.
    if (stroke.control == HierarchyStateControl::enabled) {
      Document validation = document;
      if (!validation.set_node_enabled(targets, stroke.enabled)) {
        for (const auto& id : targets)
          if (document.enabled_of(id) != stroke.enabled)
            return {false, "Object state edit was rejected"};
      }
    }
    Document candidate = document;
    std::vector<Uuid> base_targets;
    for (const auto& id : targets) {
      const auto* track = document.find_container_animation_track(id, property);
      if ((track ? track->enabled : editor_.timeline_.auto_key) &&
          animatable_property_type(document, id, property)) {
        const AnimationValue value = stroke.control == HierarchyStateControl::enabled
            ? AnimationValue{stroke.enabled}
            : AnimationValue{static_cast<std::int64_t>(stroke.visibility)};
        if (!candidate.upsert_animation_key(id, std::string(property),
            editor_.timeline_.current_frame, value, AnimationInterpolation::step)) {
          (void)editor_.session.cancel_transaction();
          return {false, "Object state key edit was rejected"};
        }
      } else {
        base_targets.push_back(id);
      }
    }
    if (!base_targets.empty()) {
      const bool changed = stroke.control == HierarchyStateControl::enabled
          ? candidate.set_node_enabled(base_targets, stroke.enabled)
          : candidate.set_visibility(base_targets, stroke.visibility);
      if (!changed) return {false, "Object state edit was rejected"};
    }
    editor_.session_.document = std::move(candidate);
  }
  editor_.evaluate();
  return {true, {}};
}
} // namespace vecto::core
