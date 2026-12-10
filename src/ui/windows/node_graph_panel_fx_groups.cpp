// Node groups in an FX Graph (docs/features/fx-graph.md section 18, fx_graph_groups.hpp).
// The stored graph stays flat: the editor shows the view of the level it is in, and its
// edits fold back onto the flat graph with the same node ids.
#include "node_graph_panel.hpp"

#include "node_graph_group_interface.hpp"
#include "vecto/core/fx_graph_groups.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

bool NodeGraphPanel::fxGrouped() const {
  if (!current_ || !fxGraph()) return false;
  const auto* graph = core::node_graph(editor_.session.document(), *current_);
  return graph && (!current_->path.empty() || !graph->fx_groups.empty());
}

const core::NodeGraphTag* NodeGraphPanel::shownGraph(bool displayed) const {
  if (!current_) return nullptr;
  const auto& document = displayed ? editor_.session.displayed_document() : editor_.session.document();
  const auto* graph = core::node_graph(document, *current_);
  if (!graph || !fxGrouped()) return graph;
  // Rebuilt only when the graph or level changes, so node pointers callers hold stay valid.
  auto& cache = fx_views_[displayed ? 1 : 0];
  if (!cache.valid || cache.path != current_->path || cache.source != *graph) {
    cache.source = *graph;
    cache.path = current_->path;
    cache.view = core::fx_group_view(*graph, current_->path);
    cache.valid = true;
  }
  return &cache.view;
}

void NodeGraphPanel::editFxView(const std::function<void(core::NodeGraphTag&)>& edit, bool presentation) {
  const auto ref = *current_;
  const auto* graph = core::node_graph(editor_.session.document(), ref);
  if (!graph) return;
  auto view = core::fx_group_view(*graph, ref.path);
  edit(view);
  finish(editor_.node_graphs.replace_node_graph(ref, core::fx_group_fold(*graph, ref.path, view), presentation));
}

std::optional<GraphOutput> NodeGraphPanel::fxFlatOutput(const std::optional<GraphOutput>& output) const {
  if (!output || !fxGrouped()) return output;
  const auto* graph = core::node_graph(editor_.session.document(), *current_);
  const auto flat = graph ? core::fx_group_flat_output(*graph, current_->path, output->node, output->socket) : std::nullopt;
  if (!flat) return std::nullopt;
  return GraphOutput{flat->first, flat->second};
}

// The group path of an FX Graph: the graph, then each entered group by name.
std::vector<QString> NodeGraphPanel::fxGroupPathNames() const {
  const auto* graph = core::node_graph(editor_.session.document(), *current_);
  if (!graph) return {};
  std::vector<QString> names{QString::fromStdString(graph->name)};
  for (const auto& id : current_->path)
    if (const auto* group = core::fx_group(*graph, id)) names.push_back(QString::fromStdString(group->name));
  return names;
}

// Edit Interface inside an FX Graph group: its sockets are the wires crossing its boundary,
// so the dialog renames and reorders them (and the group) without adding or retyping.
void NodeGraphPanel::editFxGroupInterface() {
  const auto ref = *current_;
  const auto* view = shownGraph();
  if (!view || ref.path.empty() || !canvas_->socketRows) return;
  auto replacement = *view;
  // The names and types the Group Input and Group Output cards show.
  for (const auto& node : view->nodes) {
    const bool input = node.kind == core::PropertyGraphNodeKind::group_input;
    if (!input && node.kind != core::PropertyGraphNodeKind::group_output) continue;
    const auto rows = canvas_->socketRows(node);
    const auto& shown = input ? rows.outputs : rows.inputs;
    auto& sockets = input ? replacement.group_inputs : replacement.group_outputs;
    for (std::size_t i = 0; i < sockets.size() && i < shown.size(); ++i) {
      sockets[i].name = shown[i].name;
      sockets[i].type = shown[i].type;
    }
  }
  if (!edit_graph_group_interface(replacement, this, true) || current_ != ref) return;
  edit([&](core::NodeGraphTag& graph) {
    graph.name = replacement.name;
    graph.group_inputs = replacement.group_inputs;
    graph.group_outputs = replacement.group_outputs;
  });
}

}  // namespace vecto::ui::windows
