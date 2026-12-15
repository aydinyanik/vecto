#include "shader_ramp_controls.hpp"
#include "data_cell_fields.hpp"
#include "node_graph_panel.hpp"
#include "../tablet_input.hpp"
#include "node_graph_socket_rows.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "node_graph_group_controls.hpp"
#include "node_graph_group_interface.hpp"
#include "tracking_field_link.hpp"
#include "canonical_noise_remap_control.hpp"
#include "attribute_tooltips.hpp"
#include "menu_button.hpp"
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
void NodeGraphPanel::setupGroups(QVBoxLayout*) {
  // The Groups button's flyout: the group path (each level, the current one checked),
  // then the group commands. Rebuilt each time it opens so it follows the selection.
  auto* menu = new QMenu(groups_); menu->setObjectName("nodeGraphGroupsMenu"); menu->setToolTipsVisible(true);
  // Opened on click rather than through setMenu, so Qt adds no second menu indicator.
  connect(groups_, &QPushButton::clicked, menu, [this, menu] { menu->popup(left_aligned_popup_position(*groups_, menu->sizeHint())); });
  connect(menu, &QMenu::aboutToShow, this, [this, menu] {
    for (auto* action : menu->actions()) {
      menu->removeAction(action);
      if (auto* submenu = action->menu()) submenu->deleteLater();
      action->deleteLater();
    }
    const auto names = groupPathNames();
    for (std::size_t depth = 0; depth < names.size(); ++depth) {
      auto* level = menu->addAction(QString(int(depth) * 3, QChar(' ')) + names[depth]);
      level->setObjectName(QStringLiteral("nodeGraphGroupPath_%1").arg(depth));
      level->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphGroupPath")));
      level->setCheckable(true); level->setChecked(depth + 1 == names.size());
      const auto ref = current_;
      connect(level, &QAction::triggered, this, [this, ref, depth] {
        if (!current_ || current_ != ref || depth > current_->path.size()) return;
        auto target = *current_; target.path.resize(depth); setGraph(std::move(target)); canvas_->frameAll();
      });
    }
    addGroupActions(*menu);
  });
  canvas_->groupRequested = [this] { groupSelection(); };
  canvas_->ungroupRequested = [this] { ungroupSelection(); };
  canvas_->enterGroupRequested = [this](const auto& id) { enterGroup(id); };
  canvas_->parentGroupRequested = [this] { leaveGroup(); };
  canvas_->emptyDoubleClicked = [this] {
    if (current_ && !current_->path.empty()) leaveGroup();
    else canvas_->frameAll();
  };
  canvas_->schemaPropertyChanged = [this](const auto& id, int property) { changeGroupProperty(id, property); };
  // An Image Output's structure (procedural-materials.md 5): one undo step, never keyed.
  canvas_->imageOutputChanged = [this](const core::Uuid& id, const std::string& row, int value) {
    if (row == kNodeGraphImageMain && !value) {  // the graph keeps a Main: choose another output instead
      refresh();
      return;
    }
    edit([&](core::NodeGraphTag& graph) { node_graph_apply_structure(graph, id, row, value); });
  };
  canvas_->attributeNameChanged = [this](const core::Uuid& id, const std::string& text) {
    edit([&](core::NodeGraphTag& graph) {
      node_graph_apply_structure_text(graph, id, kNodeGraphRasterizeAttributeName, text);
    });
  };
  canvas_->socketRows = [this](const auto& node) {
    return node_graph_socket_rows(editor_.session.displayed_document(), node, current_ ? current_->owner : core::Uuid{},
                                  current_ ? current_->tag : core::Uuid{});
  };
  canvas_->trackEditor = [this](const auto& id) -> QWidget* {
    if (!current_) return nullptr;
    return make_graph_track_picker(editor_, *current_, id, this, [this] { changed_(); refresh(); }, failed_);
  };
  const auto noise_nodes = [this](const core::Uuid& id) {
    std::vector<core::Uuid> nodes;
    if (current_) if (const auto* graph = core::node_graph(editor_.session.document(), *current_))
      for (const auto& node : graph->nodes) if (node.kind == core::PropertyGraphNodeKind::noise &&
          (node.id == id || (selected(id) && selected(node.id)))) nodes.push_back(node.id);
    return nodes;
  };
  canvas_->noiseEdit = [this, noise_nodes](const auto& id, const auto& patch) {
    if (!current_) return core::ActionResult{false, "No node graph"};
    return editor_.node_graphs.edit_graph_noise(core::graph_authored_ref(editor_.session.document(), *current_), noise_nodes(id), patch);
  };
  canvas_->noiseRemapEditor = [this, noise_nodes](const auto& id) -> QWidget* {
    if (!current_) return nullptr;
    const auto ref = core::graph_authored_ref(editor_.session.document(), *current_);
    const NoiseAnimationAddresses addresses = [this, ref, id, noise_nodes](std::string_view field) {
      std::vector<core::AnimationPropertyAddress> result;
      const auto* graph = core::node_graph(editor_.session.displayed_document(), ref);
      for (const auto& node_id : noise_nodes(id)) {
        const auto* node = graph ? core::graph_node(*graph, node_id) : nullptr;
        const auto* settings = graph ? core::graph_node_settings(*graph, node_id) : nullptr;
        if (!node || !settings || core::graph_input(*node, core::graph_noise_input_port(field))) return std::vector<core::AnimationPropertyAddress>{};
        const core::AnimationPropertyAddress address{ref.owner, core::graph_parameter_property(ref.tag, settings->id, "noise." + std::string(field))};
        if (std::ranges::find(result, address) == result.end()) result.push_back(address);
      }
      return result;
    };
    return new CanonicalNoiseRemapControl(editor_, addresses, [this] { changed_(); refresh(); }, changed_, failed_, nullptr,
        [this, ref, id, noise_nodes](const auto& patch) { return editor_.node_graphs.edit_graph_noise(ref, noise_nodes(id), patch); });
  };
  canvas_->rampEditor = [this](const auto& id) -> QWidget* {
    if (!current_) return nullptr;
    const auto ref = core::graph_authored_ref(editor_.session.document(), *current_);
    auto* ramp = new ShaderRampControls(editor_, [ref, id] { return std::vector<ShaderRampControls::Target>{{ref, id}}; },
                                        [this] { changed_(); refresh(); }, failed_, nullptr);
    ramp->setAutoFillBackground(true);
    ramp->refresh();
    return ramp;
  };
  canvas_->dataEditor = [this](const core::Uuid& id) -> QWidget* {
    if (!current_) return nullptr;
    const auto* graph = core::node_graph(editor_.session.displayed_document(), *current_);
    const auto* node = graph ? core::graph_node(*graph, id) : nullptr;
    if (!node) return nullptr;
    auto* fields = new DataCellFields(editor_);
    fields->refresh(node->data_cell);
    // A pick edits this node and the other selected Data Table nodes in one undo step.
    fields->changed = [this, id](core::GraphDataCell cell) {
      edit([&](core::NodeGraphTag& graph) {
        std::vector<core::Uuid> nodes;
        for (const auto& candidate : graph.nodes) {
          if (candidate.kind != core::PropertyGraphNodeKind::data_table) continue;
          if (candidate.id == id || (selected(id) && selected(candidate.id))) nodes.push_back(candidate.id);
        }
        for (const auto& node : nodes)
          if (auto* settings = core::graph_node_settings(graph, node)) settings->data_cell = cell;
      });
    };
    return fields;
  };
  canvas_->referenceChanged = [this](const auto& id, auto reference) {
    if (const auto* card = canvas_->nodeCard(id); card && card->node().kind == core::PropertyGraphNodeKind::sample_field &&
        reference.absolute && !reference.target.empty() && !editor_.session.displayed_document().find_field(reference.target)) {
      failed_("Sample Field requires a Field object"); return;
    }
    if (!refreshing_) edit([&](auto& graph) { if (auto* node = core::graph_node_settings(graph, id)) node->reference = std::move(reference); });
  };
  canvas_->interfaceSocketRequested = [this](const auto& input, const auto& output) {
    if (!current_ || current_->path.empty()) return;
    if (fxGraph()) {
      failed_("An FX Graph group's sockets follow the wires that cross its edge: wire nodes outside the group to add them.");
      return;
    }
    const auto ref = *current_; finishNumeric();
    if (input) finish(editor_.node_graphs.expose_graph_node_input(ref, input->node, input->port));
    else if (output) finish(editor_.node_graphs.expose_graph_node_output(ref, output->node, output->socket));
  };
}
void NodeGraphPanel::refreshGroups() {
  const bool nested = current_ && !current_->path.empty();
  up_->setEnabled(nested);
  if (nested) enabled_->setEnabled(false);
  graphs_->lineEdit()->setReadOnly(nested);
}
// The graph, then each entered group by name: the Groups flyout's path.
std::vector<QString> NodeGraphPanel::groupPathNames() const {
  if (!current_) return {};
  if (fxGraph()) return fxGroupPathNames();
  std::vector<QString> names;
  auto ref = *current_; ref.path.clear();
  for (std::size_t depth = 0; depth <= current_->path.size(); ++depth) {
    const auto* graph = core::node_graph(editor_.session.document(), ref); if (!graph) break;
    names.push_back(QString::fromStdString(graph->name));
    if (depth < current_->path.size()) ref.path.push_back(current_->path[depth]);
  }
  return names;
}
void NodeGraphPanel::groupSelection() {
  if (!current_ || canvas_->selectedNodes().empty()) return;
  finishNumeric(); const auto result = editor_.node_graphs.group_graph_selection(*current_, canvas_->selectedNodes()); finish(result);
  // The new group: an FX Graph's newest group card, else the new group node.
  const auto* graph = result.ok ? core::node_graph(editor_.session.document(), *current_) : nullptr;
  if (graph && fxGraph()) {
    if (!graph->fx_groups.empty()) canvas_->selectNode(graph->fx_groups.back().id);
  } else if (graph && !graph->nodes.empty()) {
    canvas_->selectNode(graph->nodes.back().id);
  }
}
void NodeGraphPanel::ungroupSelection() {
  if (!current_) return;
  finishNumeric(); finish(editor_.node_graphs.ungroup_graph_selection(*current_, canvas_->selectedNodes()));
}
void NodeGraphPanel::enterGroup(const core::Uuid& id) {
  if (!current_) return;
  const auto* graph = shownGraph();
  const auto* node = graph ? core::graph_node_settings(*graph, id) : nullptr;
  if (!node || node->kind != core::PropertyGraphNodeKind::group) return;
  auto ref = *current_; ref.path.push_back(id); setGraph(std::move(ref)); canvas_->frameAll();
}
void NodeGraphPanel::leaveGroup() {
  if (!current_ || current_->path.empty()) return;
  auto ref = *current_; const auto id = ref.path.back(); ref.path.pop_back(); setGraph(std::move(ref)); canvas_->selectNode(id);
}
void NodeGraphPanel::editGroupInterface() {
  if (!current_ || current_->path.empty()) return;
  finishNumeric(); const auto ref = *current_;
  if (fxGraph()) { editFxGroupInterface(); return; }
  const auto* graph = core::node_graph(editor_.session.document(), ref); if (!graph) return;
  auto replacement = *graph;
  if (edit_graph_group_interface(replacement, this) && current_ == ref) finish(editor_.node_graphs.replace_node_graph(ref, std::move(replacement)));
}
void NodeGraphPanel::addGroupActions(QMenu& menu, const core::Uuid& id) {
  const auto ref = current_; if (!ref) return;
  const auto* graph = shownGraph(); if (!graph) return;
  menu.addSeparator();
  const auto add = [&](const QString& label, const char* name, bool enabled, auto action) {
    auto* item = menu.addAction(label); item->setObjectName(name); item->setEnabled(enabled);
    connect(item, &QAction::triggered, this, [this, ref, action] { if (current_ == ref) action(); });
  };
  add("Group Selection\tCtrl+G", "nodeGraphGroupSelection", !canvas_->selectedNodes().empty(), [this] { groupSelection(); });
  const auto target = !id.empty() ? id : canvas_->selectedNodes().size() == 1 ? canvas_->selectedNodes().front() : core::Uuid{};
  const auto* node = core::graph_node(*graph, target);
  add("Enter Group\tTab", "nodeGraphEnterGroup", node && node->kind == core::PropertyGraphNodeKind::group, [this, target] { enterGroup(target); });
  const bool groups = std::ranges::any_of(graph->nodes, [&](const auto& n) { return selected(n.id) && n.kind == core::PropertyGraphNodeKind::group; });
  add("Ungroup\tCtrl+Alt+G", "nodeGraphUngroup", groups, [this] { ungroupSelection(); });
  add("Edit Interface…", "nodeGraphInterfaceAction", !ref->path.empty(), [this] { editGroupInterface(); });
  auto* existing = menu.addMenu("Add Existing Group"); existing->setObjectName("nodeGraphExistingGroups");
  existing->setEnabled(!editor_.session.document().node_groups().empty());
  // An FX Graph's groups belong to it; reusable group definitions are for Node Graphs.
  existing->menuAction()->setVisible(!fxGraph());
  for (const auto& definition : editor_.session.document().node_groups()) {
    auto* item = existing->addAction(QString::fromStdString(definition.name));
    item->setObjectName("nodeGraphAddGroup_" + QString::fromStdString(definition.id.text()));
    connect(item, &QAction::triggered, this, [this, ref, definition = definition.id] {
      if (current_ != ref) return;
      finishNumeric(); finish(editor_.node_graphs.add_graph_group(*current_, definition, canvas_->insertionPosition()));
    });
  }
}
void NodeGraphPanel::bindGroupNode(NodeGraphNode* card) {
  const auto id = card->node().id;
  card->groupInputs = core::graph_group_sockets(editor_.session.document(), card->node(), false);
  card->groupOutputs = core::graph_group_sockets(editor_.session.document(), card->node(), true);
  auto* controls = new NodeGraphGroupControls(editor_, card->node(),
      [this, id](std::string_view field) { return parameterAddresses(id, field); }, [this] { changed_(); refresh(); }, failed_, card);
  card->noiseInputRect = [controls](std::size_t port) { return controls->inputRect(port); };
  if (card->node().kind != core::PropertyGraphNodeKind::set_point_position)
    card->groupOutputRect = [controls](std::string_view socket) { return controls->outputRect(socket); };
  card->refreshNoise = [controls] { controls->refresh(); };
  card->refreshPrimitive = [controls](const auto&) { controls->refresh(); };
  card->setNoiseControls(controls);
  controls->propertyChanged = [this, id](int property) { changeGroupProperty(id, property); };
}
void NodeGraphPanel::changeGroupProperty(const core::Uuid& id, int property) {
  finishNumeric();
  edit([&](auto& graph) { node_graph_apply_structure(graph, id, "@geometry-property", property); });
}
void NodeGraphPanel::stampGroupCards(core::NodeGraphTag& graph) {
  for (auto& node : graph.nodes) if (core::graph_has_socket_controls(node.kind) || core::graph_is_group(node.kind) || node.kind == core::PropertyGraphNodeKind::group_value) {
    if (node.kind == core::PropertyGraphNodeKind::group && node.name.empty())
      if (const auto* definition = editor_.session.document().find_node_group(node.group_definition)) node.name = definition->name;
    if (painted_card_kind(node.kind)) continue;
    const auto* card = canvas_->nodeWidget(node.id);
    const auto inputs = core::graph_group_sockets(editor_.session.document(), node, false), outputs = core::graph_group_sockets(editor_.session.document(), node, true);
    // Presentation-only schema stamp. Sampled values never replace retained fields.
    node.native_type = card && card->groupInputs == inputs && card->groupOutputs == outputs ? card->node().native_type : "group-ui-" + std::to_string(++group_schema_revision_);
  }
}
void NodeGraphPanel::copyGroupDefinitions() {
  clipboard_groups_.clear(); clipboard_group_tracks_.clear(); std::unordered_set<std::string> copied;
  const auto collect = [&](auto&& self, const core::NodeGraphTag& graph) -> void {
    for (const auto& node : graph.nodes) if (node.kind == core::PropertyGraphNodeKind::group && copied.insert(node.group_definition.text()).second)
      if (const auto* group = editor_.session.document().find_node_group(node.group_definition)) {
        clipboard_groups_.push_back(*group);
        for (const auto& track : editor_.session.document().base_animation_tracks()) if (track.owner == group->id) clipboard_group_tracks_.push_back(track);
        self(self, *group);
      }
  };
  collect(collect, clipboard_);
}
}
