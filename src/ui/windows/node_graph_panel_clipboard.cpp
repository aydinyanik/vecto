// NodeGraphPanel clipboard: copy, paste and duplicate the selected graph nodes.
#include "node_graph_panel.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QTimer>

#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

bool NodeGraphPanel::copyNodes() {
  finishNumeric();
  const auto* graph = current_ ? core::node_graph(editor_.session.document(), *current_) : nullptr;
  if (!graph || canvas_->selectedNodes().empty()) return false;
  clipboard_ = core::copy_graph_nodes(*graph, canvas_->selectedNodes(), core::graph_authored_ref(editor_.session.document(), *current_).owner, editor_.session.document().base_animation_tracks(), clipboard_tracks_);
  std::erase_if(clipboard_.nodes, [](const auto& node) {
    return node.kind == core::PropertyGraphNodeKind::group_input || node.kind == core::PropertyGraphNodeKind::group_output ||
        node.kind == core::PropertyGraphNodeKind::fx_input || node.kind == core::PropertyGraphNodeKind::fx_output;
  });
  clipboard_document_ = fxGraph() ? std::make_shared<const core::Document>(editor_.session.document()) : nullptr;
  copyGroupDefinitions();
  for (auto& node : clipboard_.nodes) for (auto& input : node.inputs) if (input && !core::graph_node(clipboard_, *input)) input.reset();
  return !clipboard_.nodes.empty();
}

void NodeGraphPanel::pasteNodes(std::optional<core::Point> position) {
  finishNumeric(); if (!current_ || clipboard_.nodes.empty()) return;
  auto fragment = clipboard_;
  const auto origin = fragment.nodes.front().position, at = position.value_or(canvas_->insertionPosition());
  for (auto& node : fragment.nodes) { node.position.x += at.x - origin.x; node.position.y += at.y - origin.y; }
  const auto* before = core::node_graph(editor_.session.document(), *current_);
  const auto count = before ? before->nodes.size() : 0;
  const auto result = editor_.node_graphs.paste_graph_nodes(*current_, std::move(fragment), clipboard_tracks_, clipboard_groups_,
                                                            clipboard_group_tracks_, clipboard_document_.get());
  finish(result);
  if (result.ok) selectNodesFrom(count);
}

void NodeGraphPanel::duplicateNodes(std::vector<core::Uuid> ids, core::Point offset, bool instance) {
  if (!current_ || ids.empty()) return;
  finishNumeric();
  const auto* before = core::node_graph(editor_.session.document(), *current_);
  const auto count = before ? before->nodes.size() : 0;
  const auto result = editor_.node_graphs.duplicate_graph_nodes(*current_, ids, offset, instance);
  finish(result);
  if (result.ok) selectNodesFrom(count);
}

// Selects the nodes a paste or duplicate appended after the first `count`.
void NodeGraphPanel::selectNodesFrom(std::size_t count) {
  const auto* graph = current_ ? core::node_graph(editor_.session.document(), *current_) : nullptr;
  if (!graph) return;
  std::vector<core::Uuid> ids;
  for (std::size_t i = count; i < graph->nodes.size(); ++i) ids.push_back(graph->nodes[i].id);
  canvas_->selectNodes(std::move(ids));
}

}  // namespace vecto::ui::windows
