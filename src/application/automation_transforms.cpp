#include "vecto/core/automation_commands.hpp"
#include "vecto/core/alignment_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <array>
#include <unordered_map>

namespace vecto::core {
namespace {
std::string arrange_label(const ArrangeRequest& request) {
  static constexpr std::array<std::string_view, 4> transforms{
      "Mirror Horizontally", "Mirror Vertically", "Rotate Clockwise 90 Degrees", "Rotate Counterclockwise 90 Degrees"};
  if (request.kind == ArrangeKind::distribute) return "Distribute Selection";
  if (request.kind == ArrangeKind::transform) return std::string(transforms[static_cast<std::size_t>(request.operation)]);
  return request.reference == AlignmentReference::selection ? "Align Selection" : "Align to Artboard";
}
}  // namespace

ArrangeReceipt AutomationCommands::arrange(const AutomationState& expected, const ArrangeRequest& request) {
  auto& session = editor_.session_;
  ArrangeReceipt receipt;
  receipt.label = arrange_label(request);
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.targets.empty() || request.targets.size() > kSelectionTargets)
    return finish(LifecycleRefusal{"limit_exceeded", "Arrange 1 to 256 targets"});
  std::unordered_map<std::string_view, Uuid> nodes;
  for (const auto& id : session.document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  for (const auto& text : request.targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { receipt.refused.push_back({text, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { receipt.refused.push_back({text, {}, "duplicate"}); continue; }
    if (session.document.effective_lock(found->second, LockScope::transform)) { receipt.refused.push_back({text, {}, "locked"}); continue; }
    ids.push_back(found->second);
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be arranged; nothing changed"});

  // The desktop's preview/commit transaction, captured over the explicit targets instead of
  // the selection; one history step labelled as the desktop labels it.
  const auto history = session.history_revision;
  auto result = editor_.session.begin_target_transaction(receipt.label, ids);
  if (result.ok) {
    result = request.kind == ArrangeKind::align ? editor_.alignment.stream_alignment(request.edge, request.reference)
        : request.kind == ArrangeKind::distribute ? editor_.alignment.stream_distribution(request.distribution)
        : editor_.alignment.stream_selection_transform(request.operation);
    if (result.ok) result = editor_.session.commit_transaction();
    else if (session.transaction) (void)editor_.session.cancel_transaction();
  }
  if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  return finish();
}

}  // namespace vecto::core
