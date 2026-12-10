#include "vecto/core/editor_core.hpp"
#include "vecto/core/field_commands.hpp"

#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }
}  // namespace

ActionResult FieldCommands::stream_paint_field_grid(const Uuid& id, PaintFieldGrid grid) {
  if (!editor_.session_.transaction) return failure("Paint Field painting requires an active transaction");
  const auto* field = editor_.session_.document.find_field(id);
  if (!field) return failure("Paint Field is unavailable");
  if (editor_.session_.document.effective_lock(id, LockScope::full_branch)) return failure("Paint Field is locked");
  if (!valid_paint_field_grid(grid)) return failure("Paint Field grid is invalid");
  auto replacement = *field;
  replacement.paint_grid = std::move(grid);
  if (!editor_.session_.document.replace_field(id, std::move(replacement))) return failure("Paint Field edit was rejected");
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  editor_.evaluate();
  return success();
}

ActionResult FieldCommands::clear_paint_fields(const std::vector<Uuid>& fields) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return failure("Clearing paint requires an idle, open document");
  std::vector<FieldIntent> replacements;
  for (const auto& id : fields) {
    const auto* field = editor_.session_.document.find_field(id);
    if (!field || editor_.session_.document.effective_lock(id, LockScope::full_branch)) return failure("Select unlocked Paint Fields");
    if (field->paint_grid.empty()) continue;
    auto replacement = *field;
    replacement.paint_grid.clear();
    replacements.push_back(std::move(replacement));
  }
  if (replacements.empty()) return success();
  Document candidate = editor_.session_.document;
  if (!candidate.replace_fields(std::move(replacements))) return failure("Paint Field edit was rejected");
  const auto before = editor_.snapshot();
  publish_component_edit(editor_.session_.document, std::move(candidate), fields);
  editor_.evaluate();
  editor_.push_history("Clear Paint Field", before);
  return success();
}

}  // namespace vecto::core
