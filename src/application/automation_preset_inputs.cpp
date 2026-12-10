#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_constraints.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/property_commands.hpp"
#include "automation_command_scope.hpp"
namespace vecto::core {
RigEditReceipt AutomationCommands::unpack_preset(const AutomationState& expected, const Uuid& owner, const Uuid& placement) {
  RigEditReceipt receipt;
  if (auto refusal = edit_precondition(expected)) { receipt.refusal = std::move(refusal); receipt.state = state(); return receipt; }
  AutomationCommandScope scope(editor_);
  const auto result = editor_.properties.unpack_preset(owner, placement);
  const auto outcome = scope.finish(result.ok);
  receipt.state = state();
  if (!result.ok) { receipt.refusal = LifecycleRefusal{"command_refused", result.message}; return receipt; }
  receipt.committed = true; receipt.history_recorded = outcome.recorded; receipt.label = outcome.label;
  return receipt;
}
}
