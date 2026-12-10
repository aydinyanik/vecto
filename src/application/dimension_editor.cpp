#include "vecto/core/editor_core.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/published_frame.hpp"

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }
}
ActionResult CreationCommands::create_dimension(const DimensionIntent& dimension, CreationMode mode) {
  std::string problem;
  if (!valid_dimension(dimension) || !measure_dimension(editor_.session.displayed_document(), dimension, problem,
      attachment_geometry(editor_.frame.scene().items.view())))
    return failure(problem.empty() ? "Invalid Dimension settings" : problem);
  return create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional,
      false, nullptr, nullptr, nullptr, false, false, nullptr, nullptr, false, nullptr, nullptr, &dimension);
}
ActionResult CreationCommands::attach_dimension_point(const std::vector<Uuid>& owners, bool start, const PointAttachment& point) {
  if (!editor_.session_.document_open || editor_.session_.transaction) return failure("Cannot attach during another edit");
  std::string problem;
  if (!resolve_point_attachment(editor_.session.displayed_document(), point, problem,
      attachment_geometry(editor_.frame.scene().items.view())(point.object))) return failure(problem);
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  bool changed = false;
  for (const auto& id : owners) {
    const auto* group = candidate.find_group(id);
    if (!group || !group->dimension) continue;
    if (candidate.effective_lock(id, LockScope::full_branch)) return failure("Dimension is locked");
    auto copy = *group;
    auto& endpoint = start ? copy.dimension->start : copy.dimension->end;
    if (endpoint == point) continue;
    endpoint = point;
    if (!candidate.replace_group(id, std::move(copy))) return failure("Invalid Dimension attachment");
    changed = true;
  }
  if (!changed) return success();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate(); editor_.push_history(start ? "Attach Dimension Start" : "Attach Dimension End", before);
  return success();
}
}
