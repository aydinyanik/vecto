#include "solved_channel_edits.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/solved_camera.hpp"

#include <algorithm>
#include <string>

namespace vecto::core {
namespace {
// Once per edit transaction (a stream of steps) or per command.
void note(EditorCore& editor, const std::vector<Uuid>& owners, std::string_view property) {
  auto& transaction = editor.session_.transaction;
  if (transaction && transaction->solved_skip_noted) return;
  if (transaction) transaction->solved_skip_noted = true;
  editor.session_.notice = solved_channels_skipped_text(editor.session_.document, owners, property);
}
} // namespace

ActionResult apply_unsolved_edits(EditorCore& editor, const std::vector<PropertyEdit>& edits, const std::vector<Uuid>& targets) {
  const auto& evaluation = editor.node_graphs.graph_evaluation();
  if (evaluation.solved_writes.empty()) return editor.apply_edits(edits, targets);
  // Each edit's own targets, decided before anything is applied (applying re-evaluates the graphs).
  std::vector<std::vector<Uuid>> kept(edits.size());
  std::vector<Uuid> skipped;
  std::string skipped_property;
  for (std::size_t i = 0; i < edits.size(); ++i)
    for (const auto& target : targets) {
      if (!applied_solved_write(evaluation, target, edits[i].id)) { kept[i].push_back(target); continue; }
      if (std::ranges::find(skipped, target) == skipped.end()) skipped.push_back(target);
      if (skipped_property.empty()) skipped_property = edits[i].id;
    }
  if (skipped.empty()) return editor.apply_edits(edits, targets);
  const auto text = solved_channels_skipped_text(editor.session_.document, skipped, skipped_property);
  if (std::ranges::all_of(kept, &std::vector<Uuid>::empty)) return {false, text};
  // Consecutive edits with the same targets go together; a failing group restores the whole edit.
  const auto before = editor.snapshot();
  for (std::size_t first = 0; first < edits.size();) {
    auto last = first + 1;
    while (last < edits.size() && kept[last] == kept[first]) ++last;
    if (!kept[first].empty()) {
      const std::vector<PropertyEdit> group(edits.begin() + std::ptrdiff_t(first), edits.begin() + std::ptrdiff_t(last));
      if (const auto result = editor.apply_edits(group, kept[first]); !result.ok) { editor.restore(before); return result; }
    }
    first = last;
  }
  note(editor, skipped, skipped_property);
  return {true, {}};
}

void drop_solved_targets(EditorCore& editor, std::vector<Uuid>& targets, std::initializer_list<std::string_view> properties) {
  const auto& evaluation = editor.node_graphs.graph_evaluation();
  if (evaluation.solved_writes.empty()) return;
  std::vector<Uuid> skipped;
  std::string_view skipped_property;
  std::erase_if(targets, [&](const Uuid& target) {
    for (const auto property : properties)
      if (applied_solved_write(evaluation, target, property)) {
        skipped.push_back(target);
        if (skipped_property.empty()) skipped_property = property;
        return true;
      }
    return false;
  });
  if (!skipped.empty()) note(editor, skipped, skipped_property);
}
} // namespace vecto::core
