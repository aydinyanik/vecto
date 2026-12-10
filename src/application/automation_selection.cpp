#include "vecto/core/automation_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <string_view>
#include <unordered_map>

namespace vecto::core {

SelectionReceipt AutomationCommands::edit_selection(const AutomationState& expected, SelectionEditKind kind,
                                                    std::span<const std::string> targets,
                                                    const std::optional<std::string>& primary) {
  auto& session = editor_.session_;
  SelectionReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    receipt.selection = session.selection.ordered;
    receipt.primary = session.selection.primary;
    return receipt;
  };
  if (!session.document_open) return finish(LifecycleRefusal{"document_closed", "No document is open"});
  if (busy()) return finish(LifecycleRefusal{"busy", "Finish the active edit, audition or transaction first"});
  if (state() != expected)
    return finish(LifecycleRefusal{"stale_context", "The document, history, selection or editing context changed"});
  const bool clear = kind == SelectionEditKind::clear;
  if (targets.size() > kSelectionTargets)
    return finish(LifecycleRefusal{"limit_exceeded", "A selection edit names at most 256 targets"});
  if (clear != targets.empty() || (kind == SelectionEditKind::primary && targets.size() != 1) ||
      (primary && kind != SelectionEditKind::replace))
    return finish(LifecycleRefusal{"invalid_request", "Invalid selection targets for this gesture"});

  const auto& document = session.document;
  const auto& current = session.selection.ordered;
  std::vector<Uuid> ids;
  if (!clear) {
    // Resolve against existing nodes so untrusted text is never interned.
    std::unordered_map<std::string_view, Uuid> nodes;
    for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
    for (const auto& text : targets) {
      const auto found = nodes.find(text);
      if (found == nodes.end()) { receipt.refused.push_back({text, "not_found"}); continue; }
      const auto id = found->second;
      const bool selected = std::ranges::find(current, id) != current.end();
      const bool deselecting = kind == SelectionEditKind::toggle && selected;
      if (kind == SelectionEditKind::primary && !selected) {
        receipt.refused.push_back({text, "not_selected"}); continue;
      }
      if (!deselecting && kind != SelectionEditKind::primary) {
        if (document.effective_lock(id, LockScope::selection)) { receipt.refused.push_back({text, "locked"}); continue; }
        if (!document.effective_visibility(id)) { receipt.refused.push_back({text, "hidden"}); continue; }
      }
      ids.push_back(id);
    }
    if (primary && std::ranges::find(targets, *primary) == targets.end())
      receipt.refused.push_back({*primary, "primary_not_in_targets"});
    if (!receipt.refused.empty())
      return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be selected; nothing changed"});
  }

  // Compute the gesture's result exactly as SessionCommands::select applies it per target,
  // then commit it as one set_selection call (one "Select Objects" history step).
  std::vector<Uuid> ordered = kind == SelectionEditKind::replace ? std::vector<Uuid>{} : current;
  std::optional<Uuid> next = session.selection.primary;
  for (const auto& id : ids) {
    const auto found = std::ranges::find(ordered, id);
    if (kind == SelectionEditKind::toggle && found != ordered.end()) {
      ordered.erase(found);
      next = ordered.empty() ? std::nullopt : std::optional<Uuid>{ordered.back()};
      continue;
    }
    if (found == ordered.end() && kind != SelectionEditKind::primary) ordered.push_back(id);
    next = id;
  }
  if (kind == SelectionEditKind::replace)
    next = primary ? *std::ranges::find_if(ids, [&](const Uuid& id) { return id.text() == *primary; })
                   : std::optional<Uuid>{ordered.back()};
  const auto before = session.selection;
  const auto history = session.history_revision;
  const auto result = clear ? editor_.session.clear_selection() : editor_.session.set_selection(ordered, next);
  if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
  receipt.changed = session.selection != before;
  receipt.history_recorded = session.history_revision != history;
  return finish();
}

}  // namespace vecto::core
