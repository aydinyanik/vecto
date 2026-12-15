#include "vecto/core/graph_shader.hpp"
#include "material_texture_source.hpp"
#include <QtCore/QFileInfo>
#include "vecto/core/image_intent.hpp"
#include "vecto/core/material_commands.hpp"
#include "node_graph_panel.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/fx_graph_groups.hpp"
#include "node_graph_add_menu_catalog.hpp"
#include "node_graph_card_paint.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "node_graph_panel_fields.hpp"
#include "node_graph_node_addresses.hpp"
#include "node_graph_node_attributes.hpp"
#include "hotkey_preferences.hpp"
#include "node_graph_preferences.hpp"
#include "node_graph_painted_card.hpp"
#include "node_graph_socket_rows.hpp"
#include "tracking_field_link.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "attribute_tooltips.hpp"
#include "ui_icons.hpp"
#include <QTimer>
#include <QtWidgets/QApplication>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

NodeGraphPanel::~NodeGraphPanel() {
  // ~QWidget hides this window after the members are gone, and the focus-out it sends
  // would commit a focused graph-name or card field through destroyed callbacks.
  // Finish that field while the panel's callbacks still exist.
  if (auto* focused = QApplication::focusWidget(); focused && (focused == this || isAncestorOf(focused)))
    focused->clearFocus();
}

NodeGraphPanel::NodeGraphPanel(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName("nodeGraphPanel");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(0);
  auto* toolbar = new QWidget(this); toolbar->setObjectName("nodeGraphToolbar"); layout->addWidget(toolbar);
  auto* bar = new QHBoxLayout(toolbar); bar->setContentsMargins(8, 4, 8, 4); bar->setSpacing(6);
  // Add Graph lives in the Graph… menu; the action persists so it works with no graph open.
  add_graph_ = new QAction("Add Graph", this); add_graph_->setObjectName("nodeGraphAdd");
  add_graph_->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphAddGraph")));
  connect(add_graph_, &QAction::triggered, this, [this] {
    finishNumeric(); const auto result = editor_.node_graphs.add_node_graphs();
    if (result.ok && editor_.session.selection().primary) {
      const auto* owner = editor_.session.document().object_of(*editor_.session.selection().primary);
      if (owner && !owner->node_graphs.empty()) current_ = core::NodeGraphRef{*editor_.session.selection().primary, owner->node_graphs.back().id};
    }
    finish(result);
  });
  // Folder Up leaves the entered group; it is off at the graph's top level.
  up_ = new QPushButton(toolbar); up_->setObjectName("nodeGraphUp");
  set_icon_button(up_, u"folder-up", attribute_tooltip(QStringLiteral("NodeGraphUp")));
  bar->addWidget(up_);
  connect(up_, &QPushButton::clicked, this, [this] { leaveGroup(); });
  graphs_ = new QComboBox(toolbar); graphs_->setObjectName("nodeGraphPicker"); graphs_->setAccessibleName("Attached node graphs");
  graphs_->setEditable(true); graphs_->setInsertPolicy(QComboBox::NoInsert); graphs_->setFixedWidth(180); bar->addWidget(graphs_);
  graphs_->lineEdit()->setObjectName("nodeGraphName"); graphs_->lineEdit()->setAccessibleName("Node graph name");
  connect(graphs_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0 || !current_) return;
    finishNumeric(); current_->tag = core::Uuid{graphs_->itemData(index).toString().toStdString()}; current_->path.clear(); refresh();
  });
  connect(graphs_->lineEdit(), &QLineEdit::editingFinished, this, [this] {
    if (refreshing_) return;
    const auto name = graphs_->currentText().trimmed();
    if (!name.isEmpty() && current_ && current_->path.empty()) edit([&](auto& graph) { graph.name = name.toStdString(); }, true);
  });
  auto* graph_menu = new QPushButton(toolbar); graph_menu->setObjectName("nodeGraphActions");
  set_icon_button(graph_menu, u"menu", attribute_tooltip(QStringLiteral("NodeGraphMenu")));
  bar->addWidget(graph_menu);
  connect(graph_menu, &QPushButton::clicked, this, [this, graph_menu] {
    showGraphMenu(graph_menu->mapToGlobal(QPoint{0, graph_menu->height()}));
  });
  enabled_ = new MixedStateCheckBox("Enabled", toolbar, true); enabled_->setObjectName("nodeGraphEnabled"); bar->addWidget(enabled_);
  enabled_key_ = component_key(editor_, "Graph Enabled", [this] { return enabledAddresses(); },
      [this] { changed_(); refresh(); }, failed_, this, enabled_); enabled_key_->hide();
  connect(enabled_, &QCheckBox::clicked, this, [this](bool value) {
    if (!refreshing_) { finishNumeric(); finish(editor_.node_graphs.edit_graph_values(enabledAddresses(), value)); }
  });
  // Add Node and Groups open menus, so both carry the shared chevron after their label.
  create_ = button(bar, "Add Node", "nodeGraphAddNode", [this] { showAddMenu(); });
  create_->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphAddNode")));
  set_menu_chevron(*create_);
  // The Groups flyout (setupGroups) holds the group path and group commands.
  groups_ = button(bar, "Groups", "nodeGraphGroups", [] {});
  groups_->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphGroups")));
  set_menu_chevron(*groups_);
  bar->addStretch();
  // Auto Arrange sits beside Snap to Grid and follows it: snapped graphs arrange on the grid.
  // One Arrange: the selection when two or more nodes are selected, otherwise every node.
  auto* arrange = button(bar, "Arrange", "nodeGraphArrange", [this] { canvas_->arrangeNodes(); });
  // The canvas owns the NodeGraphArrange key (L by default); the tooltip shows its binding.
  arrange->setProperty("hotkeyExcluded", true);
  hotkeys().observe(arrange, [arrange] {
    const auto binding = hotkeys().binding(QStringLiteral("NodeGraphArrange"));
    const auto help = attribute_tooltip(QStringLiteral("NodeGraphArrange"));
    arrange->setToolTip(help + (binding.empty() ? QString{} : QStringLiteral(" · ") + binding.text()));
  });
  // Snap to Grid is an application preference shared by every node graph panel.
  auto* snap = new QPushButton(toolbar); snap->setObjectName("nodeGraphSnapToGrid");
  set_icon_button(snap, u"magnet", attribute_tooltip(QStringLiteral("NodeGraphSnapToGrid")), {16, 16});
  // Square, so the checked fill keeps 4 px around the icon on every side.
  snap->setFixedSize(24, 24);
  snap->setCheckable(true);
  snap->setChecked(node_graph_preferences().snap_to_grid());
  bar->addWidget(snap);
  connect(snap, &QPushButton::clicked, this, [this, snap](bool checked) {
    if (node_graph_preferences().set_snap_to_grid(checked)) return;
    snap->setChecked(!checked);
    failed_(QStringLiteral("Could not save the Snap to Grid setting."));
  });
  connect(&node_graph_preferences(), &NodeGraphPreferences::snapToGridChanged, snap, &QPushButton::setChecked);
  // Frame Selected sits left of Frame All; both match the Graph… menu's framing commands.
  frame_selected_ = button(bar, "Frame Selected", "nodeGraphFrameSelected", [this] { canvas_->frameAll(true); });
  frame_selected_->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphFrameSelected")));
  frame_selected_->setEnabled(false);
  auto* frame_all = button(bar, "Frame All", "nodeGraphFrameAll", [this] { canvas_->frameAll(); });
  frame_all->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphFrameAll")));
  auto* body = new QSplitter(Qt::Horizontal, this); body->setChildrenCollapsible(false); layout->addWidget(body, 1);
  canvas_ = new NodeGraphCanvas(body); body->addWidget(canvas_);
  canvas_->configureNativeEditor(editor_, [this](const core::Uuid& id) {
    return [this, id](std::string_view field) { return cardAddresses(id, field); };
  }, [this] { changed_(); refresh(); }, failed_);
  // FX nodes take their side-input sockets from the FX kind in the graph's Style.
  canvas_->socketRows = [this](const core::PropertyGraphNode& node) {
    const bool fx = core::fx_graph_node_kind(node.kind) && current_;
    return node_graph_socket_rows(editor_.session.document(), node, fx ? current_->owner : core::Uuid{},
                                  fx ? current_->tag : core::Uuid{});
  };
  canvas_->textureThumbnail = [this](const core::PropertyGraphNode& node) {
    const auto& document = editor_.session.displayed_document();
    const auto* board = current_ ? document.owning_artboard(current_->owner) : nullptr;
    const double fps = board ? board->timeline.fps : document.timeline().fps;
    return graph_texture_thumbnail(document, node, double(editor_.timeline.current_frame()), fps);
  };
  viewer_ = new NodeGraphViewer(body); body->addWidget(viewer_); body->setStretchFactor(0, 1); body->setSizes({800, 260});
  viewer_->iterationChanged = [this] { refreshFields(); };
  canvas_->nodeCreated = [this](NodeGraphNode* card) { bindNode(card); };
  canvas_->selectionChanged = [this] {
    frame_selected_->setEnabled(!canvas_->selectedNodes().empty());
    finishNumeric(); refreshFields(); updateViewportPreview(); selectGraphNodes(); selectFxGraphMember(); selectGraphFxMember(); changed_();
  };
  canvas_->deleteSelection = [this] { deleteNodes(); };
  canvas_->addNodeRequested = [this] { showAddMenu(); };
  canvas_->copyRequested = [this] { copyNodes(); };
  canvas_->cutRequested = [this] { if (copyNodes()) deleteNodes(); };
  canvas_->pasteRequested = [this] { pasteNodes(); };
  canvas_->duplicateRequested = [this] { duplicateNodes(canvas_->selectedNodes(), {24, 24}, false); };
  canvas_->renameRequested = [this] { if (canvas_->selectedNodes().size() == 1) renameNode(canvas_->selectedNodes().front()); };
  canvas_->contextMenuRequested = [this](const auto& id, QPoint screen, core::Point at) { showNodeMenu(id, screen, at); };
  canvas_->viewerRequested = [this](const GraphOutput& output) {
    finishNumeric();
    if (fxGraph()) { previewFxNode(output.node); return; }
    if (!current_) return;
    const auto result = editor_.node_graphs.view_graph_node(*current_, output.node, output.socket);
    finish(result);
    // In an object's image graph the canvas shows the viewed node in place (procedural-materials.md 6.2).
    if (result.ok && objectGraph() && !core::object_image_outputs(editor_.session.document(), current_->owner).empty())
      (void)editor_.evaluation.set_graph_channel(current_->owner, {{}, current_->tag});
  };
  canvas_->connectionNodeRequested = [this](auto input, auto output, QPoint screen, core::Point at) {
    // "+ Control" makes a control only for a parameter it is dropped on.
    if (fxGraph() && output && output->socket == core::kFxGraphNewControl) return;
    showAddMenu(input, output, screen, at);
  };
  canvas_->parameterDropRequested = [this](const GraphOutput& source, const core::Uuid& node, QPoint screen) {
    const auto* card = canvas_->nodeCard(node);
    if (card && card->painted && card->painted->compact()) showSettingMenu(source, node, screen);
    else showFxParameterMenu(source, node, screen);
  };
  // Node settings In Attributes or On nodes: the canvas relayouts its cards; Attributes shows the
  // selected nodes' settings in both.
  connect(&node_graph_preferences(), &NodeGraphPreferences::changed, this, [this] { changed_(); });
  canvas_->socketContextMenuRequested = [this](auto input, auto output, QPoint screen) { showSocketMenu(input, output, screen); };
  canvas_->nodesDuplicated = [this](const auto& ids, core::Point offset, bool instance) {
    duplicateNodes(ids, offset, instance);
  };
  canvas_->nodesDropped = [this](const auto& nodes, const auto& edits) { edit([&](auto& graph) {
    for (auto& node : graph.nodes)
      if (const auto i = std::ranges::find(nodes, node.id, &core::PropertyGraphNode::id); i != nodes.end()) node.position = i->position;
    applyConnections(graph, edits);
  }, edits.empty()); };
  canvas_->connectionsChanged = [this](const auto& edits) {
    if (exposeFxConnections(edits)) return;
    edit([&](auto& graph) { applyConnections(graph, edits); });
  };
  canvas_->canDropObject = [this](const core::Uuid& id) { return current_ && editor_.session.document().object_of(id); };
  canvas_->isFieldObject = [this](const core::Uuid& id) { return objectGraph() && editor_.session.document().find_field(id); };
  canvas_->fieldObjectDropped = [this](const core::Uuid& field, const core::Uuid& node, std::optional<std::size_t> port, QPoint screen) {
    dropFieldObject(field, node, port, screen);
  };
  canvas_->fieldSocketRequested = [this](const GraphOutput& source, const core::Uuid& node, bool move, QPoint screen) {
    offerFieldSockets(source, node, move, screen);
  };
  canvas_->objectDropped = [this](const core::Uuid& target, core::Point position, QPoint screen) {
    // A Material graph reads Fields through Sample Field (shader-graph.md 5.6); it has no object
    // property reads.
    if (current_ && editor_.session.document().surface_materials.graph(current_->owner)) {
      if (!editor_.session.document().find_field(target)) {
        failed_("A Material graph reads Fields: drop a Field to add a Sample Field node");
        return;
      }
      core::PropertyGraphNode node;
      node.id = core::make_uuid_v7();
      node.kind = core::PropertyGraphNodeKind::sample_field;
      node.position = position;
      node.input_values = core::graph_input_defaults(node.kind);
      node.inputs.assign(core::graph_input_count(node), {});
      node.reference.absolute = true;
      node.reference.target = target;
      edit([&](auto& graph) { graph.nodes.push_back(node); });
      canvas_->selectNode(node.id);
      return;
    }
    if (!offerObjectDrop(target, position, screen)) dropObjectProperties(target, position);
  };
  // Image files from the file manager become Image Texture nodes of a Material graph, read as
  // linked hidden document Images: no layer is placed (shader-graph.md 5.5).
  canvas_->canDropFiles = [this] {
    return current_ && editor_.session.document().surface_materials.graph(current_->owner) != nullptr;
  };
  canvas_->filesDropped = [this](const QStringList& files, core::Point position) {
    // A file already used as a linked Material texture is reused without loading it again; a
    // new file is loaded once (the command still reuses an image with the same content).
    const auto& document = editor_.session.document();
    std::vector<core::MaterialTextureFile> textures;
    try {
      for (const auto& file : files) {
        const auto path = QFileInfo(file).canonicalFilePath();
        const auto known = std::ranges::find_if(document.raster.images(), [&](const core::ImageIntent& image) {
          return image.material_texture && !image.embedded &&
                 QFileInfo(QString::fromStdString(image.locator)).canonicalFilePath() == path;
        });
        if (!path.isEmpty() && known != document.raster.images().end()) textures.push_back({known->id, std::nullopt});
        else textures.push_back({{}, prepare_material_texture(file.toStdString(), false)});
      }
    } catch (const std::exception& error) {
      failed_(QString::fromUtf8(error.what()));
      return;
    }
    std::vector<core::Uuid> created;
    const auto result = editor_.materials.add_image_textures(current_->owner, textures, position, &created);
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
    changed_(); refresh();
    canvas_->selectNodes(std::move(created));
  };
  // A dropped tag adds one compact property node per item (FX filter, constraint, physics).
  canvas_->canDropTag = [this](const OwnerTagDrag& tag) {
    const auto& document = editor_.session.document();
    return current_ && tag.document == document.id() && !core::graph_tag_nodes(document, tag.id, {}, tag.owner).empty();
  };
  canvas_->tagDropped = [this](const OwnerTagDrag& tag, core::Point position) {
    auto nodes = core::graph_tag_nodes(editor_.session.document(), tag.id, position, tag.owner);
    for (std::size_t i = 0; i < tag.more.size(); ++i)  // multi-row Tracks drag: one Track Sample each, stacked below
      std::ranges::move(core::graph_tag_nodes(editor_.session.document(), tag.more[i], {position.x, position.y + 360.0 * double(i + 1)}, tag.owner), std::back_inserter(nodes));
    edit([&](auto& graph) { graph.nodes.insert(graph.nodes.end(), nodes.begin(), nodes.end()); });
    std::vector<core::Uuid> ids;
    for (const auto& node : nodes) ids.push_back(node.id);
    canvas_->selectNodes(std::move(ids));
  };
  setupGroups(layout); setupLists(); refresh();
}

void NodeGraphPanel::setGraph(core::NodeGraphRef ref) { finishNumeric(); current_ = std::move(ref); refresh(); }

std::pair<int, int> NodeGraphPanel::toolbarButtonSpan() const {
  // Before the first layout pass, derive the centred span from the size hints.
  if (up_->height() > 0 && up_->parentWidget()->height() > 0) return {up_->y(), up_->height()};
  const int row = up_->parentWidget()->sizeHint().height();
  const int height = up_->sizeHint().height();
  return {(row - height) / 2, height};
}

void NodeGraphPanel::focusCanvas() { canvas_->setFocus(Qt::OtherFocusReason); }

void NodeGraphPanel::revealNode(const core::Uuid& id) { canvas_->selectNode(id); canvas_->frameAll(true); }

void NodeGraphPanel::selectNodeIn(const core::NodeGraphRef& ref, const core::Uuid& id) {
  // The node's graph is not the shown one (another object's graph, or the inside of a Node Group
  // placement): show it, so a shape clicked on the canvas always selects the node that gave it
  // its look. Only an object's graph: a definition is shown through one of its placements.
  const auto& document = editor_.session.document();
  const bool elsewhere = (!current_ || *current_ != ref) && document.object_of(ref.owner) &&
      core::node_graph(document, ref);
  if (elsewhere) setGraph(ref);
  if (current_ && *current_ == ref) canvas_->selectNode(id);
}

NodeGraphViewer* NodeGraphPanel::viewer() const { return viewer_; }

void NodeGraphPanel::deleteNodes() {
  edit([&](auto& graph) {
    const auto ids = core::graph_loop_selection(graph, canvas_->selectedNodes());
    std::erase_if(graph.nodes, [&](const auto& node) { return std::ranges::find(ids, node.id) != ids.end() && node.kind != core::PropertyGraphNodeKind::group_input && node.kind != core::PropertyGraphNodeKind::group_output; });
    for (auto& node : graph.nodes) for (auto& input : node.inputs)
      if (input && !core::graph_node(graph, *input)) input.reset();
  });
}

void NodeGraphPanel::refresh() {
  MotionPathUiStageScope stage("node_cards.refresh");
  refreshing_ = true;
  while (current_ && !current_->path.empty() && !core::node_graph(editor_.session.document(), *current_)) current_->path.pop_back();
  if (current_ && !core::node_graph(editor_.session.document(), *current_)) current_.reset();
  // An FX Graph resolves at any path (its groups keep it flat): leave groups that are gone.
  if (const auto* flat = current_ && fxGraph() ? core::node_graph(editor_.session.document(), *current_) : nullptr)
    while (!current_->path.empty() && !core::fx_group_path_valid(*flat, current_->path)) current_->path.pop_back();
  if (!current_ && editor_.session.selection().primary) {
    const auto* owner = editor_.session.document().object_of(*editor_.session.selection().primary);
    if (owner && !owner->node_graphs.empty()) current_ = core::NodeGraphRef{*editor_.session.selection().primary, owner->node_graphs.front().id};
  }
  const auto* graph = shownGraph();
  const auto* owner = graph ? editor_.session.document().object_of(current_->owner) : nullptr;
  const auto* sampled = graph ? shownGraph(true) : nullptr;
  const auto* board = current_ ? editor_.session.document().owning_artboard(current_->owner) : nullptr;
  const double fps = board ? board->timeline.fps : editor_.session.document().timeline().fps;
  const bool fx = graph && fxGraph();
  const QSignalBlocker block(graphs_);
  bool list_changed = graphs_->count() != (owner ? static_cast<int>(owner->node_graphs.size()) : 0);
  if (owner) for (std::size_t i = 0; i < owner->node_graphs.size() && !list_changed; ++i) {
    const auto& attached = owner->node_graphs[i];
    list_changed = graphs_->itemData(i).toString().toStdString() != attached.id.text() || graphs_->itemText(i).toStdString() != attached.name;
  }
  if (list_changed) {
    graphs_->clear();
    if (owner) for (const auto& attached : owner->node_graphs) graphs_->addItem(QString::fromStdString(attached.name), QString::fromStdString(attached.id.text()));
  }
  if (graph && !graphs_->lineEdit()->hasFocus()) graphs_->setCurrentIndex(graphs_->findData(QString::fromStdString(current_->tag.text())));
  graphs_->setEnabled(graph); enabled_->setEnabled(graph); create_->setEnabled(graph); groups_->setEnabled(graph);
  // An FX Graph is named, enabled and deleted on its FX card; its node groups keep the
  // graph flat (fx_graph_groups.hpp) and share the group row.
  graphs_->setVisible(!fx); enabled_->setVisible(!fx);
  enabled_->setChecked(sampled ? sampled->enabled : graph && graph->enabled);
  refreshGroups();
  if (graph && sampled) {
    auto displayed = core::resolved_graph_settings(*sampled); displayed.name = graph->name;
    for (auto& node : displayed.nodes) if (const auto* authored = core::graph_node(*graph, node.id)) {
      node.position = authored->position; node.name = authored->name;
      node.settings_on_card = authored->settings_on_card;  // presentation edits do not re-evaluate
    }
    stampGroupCards(displayed); canvas_->setGraph(&displayed, editor_.timeline.current_frame(), fps);
  } else canvas_->setGraph(graph, editor_.timeline.current_frame(), fps);
  frame_selected_->setEnabled(!canvas_->selectedNodes().empty());
  refreshing_ = false; refreshFields();

}

// The context toolbar's dropdown chevron: a 14 px Lucide icon right of the label.
void NodeGraphPanel::set_menu_chevron(QPushButton& button) {
  button.setLayoutDirection(Qt::RightToLeft);
  button.setIcon(ui_icon(u"chevron-down", {14, 14}));
  button.setIconSize({14, 14});
}

QPushButton* NodeGraphPanel::button(QHBoxLayout* layout, const char* label, const char* id, std::function<void()> action) {
  auto* button = new QPushButton(label, this); button->setObjectName(id); layout->addWidget(button);
  connect(button, &QPushButton::clicked, this, std::move(action)); return button;
}

bool NodeGraphPanel::selected(const core::Uuid& id) const { return std::ranges::find(canvas_->selectedNodes(), id) != canvas_->selectedNodes().end(); }

std::vector<core::AnimationPropertyAddress> NodeGraphPanel::enabledAddresses() const {
  return current_ && current_->path.empty() ? std::vector<core::AnimationPropertyAddress>{{current_->owner, core::graph_enabled_property(current_->tag)}} : std::vector<core::AnimationPropertyAddress>{};
}

std::vector<core::AnimationPropertyAddress> NodeGraphPanel::cardAddresses(const core::Uuid& id, std::string_view field) const {
  if (!current_) return {};
  return graph_node_card_addresses(editor_, *current_, [this](const core::Uuid& node) { return selected(node); }, id, field);
}
std::vector<core::AnimationPropertyAddress> NodeGraphPanel::valueAddresses(const core::Uuid& id, std::size_t port) const {
  if (!current_) return {};
  return graph_node_value_addresses(editor_, *current_, [this](const core::Uuid& node) { return selected(node); }, id, port);
}
std::vector<core::AnimationPropertyAddress> NodeGraphPanel::parameterAddresses(const core::Uuid& id, std::string_view field) const {
  if (!current_) return {};
  return graph_node_parameter_addresses(editor_, *current_, [this](const core::Uuid& node) { return selected(node); }, id, field);
}

void NodeGraphPanel::bindNode(NodeGraphNode* card) {
  const auto id = card->node().id;
  if (core::graph_has_socket_controls(card->node().kind) || core::graph_is_group(card->node().kind) || card->node().kind == core::PropertyGraphNodeKind::group_value) bindGroupNode(card);
  if (core::graph_samples_track(card->node().kind) && current_)
    bind_track_sample_card(editor_, *card, *current_, this, [this] { changed_(); refresh(); }, failed_);
  if (core::graph_is_vector_math(card->node().kind) && current_) {
    auto* controls = new NodeGraphVectorControls(editor_,
        [this, id](std::string_view field) { return field == "input.3" ? valueAddresses(id, 3) : parameterAddresses(id, field); },
        [this] { changed_(); refresh(); }, failed_, card);
    card->noiseInputRect = [controls](std::size_t port) { return controls->inputRect(port); };
    card->refreshVector = [controls, card] { controls->refresh(card->node()); };
    controls->geometryChanged = [card] { card->resizeNoise(); };
    card->setNoiseControls(controls);
  }
  if ((core::graph_is_native(card->node().kind) || card->node().kind == core::PropertyGraphNodeKind::curve_map) && current_) {
    const bool curve = card->node().kind == core::PropertyGraphNodeKind::curve_map;
    auto* controls = new NodeGraphNativeControls(editor_, card->node(),
        [this, id](std::string_view field) { return parameterAddresses(id, field); },
        [this] { changed_(); refresh(); }, failed_, card, curve ? &curve_map_controls() : nullptr);
    card->noiseInputRect = [controls, card](std::size_t port) {
      return controls->inputRect(port, bool(core::graph_input(card->node(), port)));
    };
    card->refreshPrimitive = [controls](const auto& node) { controls->refresh(node); };
    card->connectionHover = [controls](std::optional<QPointF> point) { controls->springSection(point); };
    controls->geometryChanged = [card] { card->resizeNoise(); };
    // A Material node with several results: one output socket per result row.
    if (controls->hasOutputRows()) {
      card->groupOutputs = node_graph_shader_output_sockets(card->node().kind);
      card->groupOutputRect = [controls](std::string_view socket) { return controls->outputRect(socket); };
    }
    card->setNoiseControls(controls);
  }
  card->referenceName = [this](const core::Uuid& target) { return QString::fromStdString(std::string(editor_.session.displayed_document().name_of(target))); };
  card->referenceChanged = [this, id, kind = card->node().kind](core::GraphObjectReference reference) {
    if (refreshing_) return;
    if (kind == core::PropertyGraphNodeKind::sample_field && reference.absolute && !reference.target.text().empty() &&
        !editor_.session.displayed_document().find_field(reference.target)) { failed_("Sample Field requires a Field object"); return; }
    edit([&](auto& graph) { if (auto* node = core::graph_node_settings(graph, id)) {
      node->reference = std::move(reference);
    } });
  };
  for (std::size_t port = 0; port < card->fields().size(); ++port) if (auto* row = card->fields()[port]) {
    auto* field = row->editor();
    card->animation[port] = component_key(editor_, field->accessibleName(), [this, id, port] { return valueAddresses(id, port); },
        [this] { changed_(); refresh(); }, failed_, card, field); card->animation[port]->hide();
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, id, port, field, integer = card->node().kind == core::PropertyGraphNodeKind::integer](double value) {
      if (refreshing_) return;
      if (numeric_edit_ && numeric_field_ != field) finishNumeric();
      numeric_edit_.set_targets([this, id, port] { return graph_edit_targets(editor_, valueAddresses(id, port)); });
      if (!numeric_edit_.begin("Edit Node Value")) return;
      numeric_field_ = field;
      if (numeric_edit_.check(editor_.node_graphs.edit_graph_values(valueAddresses(id, port), integer ? core::AnimationValue{std::int64_t(std::llround(value))} : core::AnimationValue{value}))) {
        changed_(); refresh();
      }
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this, field] { if (numeric_field_ == field) finishNumeric(); });
    field->setEditingCanceledCallback([this, field] {
      if (numeric_edit_ && numeric_field_ == field) numeric_edit_.cancel();
    });
  }
  for (std::size_t port = 0; port < card->booleans.size(); ++port) if (auto* field = card->booleans[port]) {
    const auto property = "boolean." + std::to_string(port);
    card->booleanAnimation[port] = component_key(editor_, field->accessibleName(), [this, id, property] { return parameterAddresses(id, property); },
        [this] { changed_(); refresh(); }, failed_, card, field); card->booleanAnimation[port]->hide();
    connect(field, &QCheckBox::clicked, this, [this, id, property](bool value) { if (!refreshing_) finish(editor_.node_graphs.edit_graph_values(parameterAddresses(id, property), value)); });
  }
  const auto bindMode = [&](QComboBox* field, AnimationKeyButton*& key, const char* property) {
    if (!field) return;
    key = component_key(editor_, field->accessibleName(), [this, id, property] { return parameterAddresses(id, property); },
        [this] { changed_(); refresh(); }, failed_, card, field); key->hide();
    connect(field, &QComboBox::activated, this, [this, id, field, property](int) {
      if (refreshing_) return;
      finishNumeric();
      finish(editor_.node_graphs.edit_graph_values(parameterAddresses(id, property), field->currentData().toString().toStdString()));
    });
  };
  bindMode(card->enumField, card->enumAnimation, "enum");
  bindMode(card->modeField, card->modeAnimation, "mode");
  if (auto* field = card->directionField) {
    field->setItemData(0, "read_animated"); field->setItemData(1, "write_property");
    bindMode(field, card->directionAnimation, "mode");
  }
  for (std::size_t port = 0; port < card->strings.size(); ++port) if (auto* field = card->strings[port]) {
    const auto property = "string." + std::to_string(port);
    bind_property_default(field, std::string{}, [this, id, property](const std::string& value) { finishNumeric(); finish(editor_.node_graphs.edit_graph_values(parameterAddresses(id, property), value)); });
    card->stringAnimation[port] = component_key(editor_, field->accessibleName(), [this, id, property] { return parameterAddresses(id, property); },
        [this] { changed_(); refresh(); }, failed_, card, field); card->stringAnimation[port]->hide();
    connect(field, &QLineEdit::editingFinished, this, [this, id, property, field] {
      if (refreshing_ || !field->isModified()) return;
      const auto value = field->text().toStdString(); field->setModified(false);
      finishNumeric(); finish(editor_.node_graphs.edit_graph_values(parameterAddresses(id, property), value));
    });
  }
}

void NodeGraphPanel::showEvent(QShowEvent* event) {
  QWidget::showEvent(event); updateViewportPreview();
  if (editor_.node_graphs.graph_viewport_preview()) QTimer::singleShot(0, this, changed_);
}
void NodeGraphPanel::hideEvent(QHideEvent* event) {
  finishNumeric();
  const bool had_preview = editor_.node_graphs.graph_viewport_preview().has_value();
  editor_.node_graphs.set_graph_viewport_node({}); QWidget::hideEvent(event);
  // Dock construction reparents/hides panels before the desktop is ready.
  if (had_preview) QTimer::singleShot(0, this, changed_);
}
void NodeGraphPanel::updateViewportPreview() {
  if (!isVisible() || fxGraph()) return;
  const auto* graph = current_ ? core::node_graph(editor_.session.document(), *current_) : nullptr;
  std::optional<core::GraphNodeRef> viewport;
  if (graph && !canvas_->selectedNodes().empty()) {
    const auto id = canvas_->selectedNodes().back();
    if (const auto* node = core::graph_node(*graph, id)) {
      viewport = core::GraphNodeRef{*current_, id};
      if (core::graph_is_loop(node->kind)) viewport->socket = "geometry";
      if (core::graph_has_reference(node->kind)) {
        const auto target = core::resolve_graph_reference(editor_.session.document(), current_->owner, node->reference);
        if (target) viewport->socket = editor_.session.document().find_field(*target) ? core::kGraphField : core::kGraphGeometry;
      }
    }
  }
  std::vector<core::Uuid> selected;
  if (viewport) selected = canvas_->selectedNodes();
  editor_.node_graphs.set_graph_viewport_node(std::move(viewport), std::move(selected));
}
void NodeGraphPanel::refreshFields() { NodeGraphPanelFields::refresh(*this); }

void NodeGraphPanel::showAddMenu(std::optional<GraphSocket> input, std::optional<GraphOutput> output,
    std::optional<QPoint> screen, std::optional<core::Point> position) {
  if (!current_) return;
  if (fxGraph()) { showFxAddMenu(input, output, screen, position); return; }
  finishNumeric();
  const auto ref = current_;
  const bool connecting = input || output;
  const auto* origin = input ? canvas_->nodeCard(input->node) : output ? canvas_->nodeCard(output->node) : nullptr;
  if (connecting && !origin) return;
  const auto required = input ? origin->inputType(input->port) : output ? origin->outputType(output->socket) : QString{};
  core::PropertyGraphNode own_properties; own_properties.kind = core::PropertyGraphNodeKind::read_animated;
  const auto specs = connecting ? core::graph_node_properties(editor_.session.document(), current_->owner, own_properties) : std::vector<core::GraphWriteProperty>{};
  QMenu menu(this); menu.setObjectName("nodeGraphAddNodeMenu");
  menu.setStyleSheet("QMenu { menu-scrollable: 1; }");
  auto* search_action = new QWidgetAction(&menu);
  auto* search = new QLineEdit(&menu); search->setObjectName("nodeGraphNodeSearch"); search->setPlaceholderText("Search nodes and modes…"); search->setAccessibleName("Search graph nodes and modes");
  if (connecting) search->setPlaceholderText("Search compatible nodes…");
  search_action->setDefaultWidget(search); menu.addAction(search_action);
  std::vector<QAction*> choices;
  std::vector<QMenu*> categories;
  std::vector<core::PropertyGraphNodeKind> families;
  QAction* triggered{};
  for (const auto category : {"Input", "Math", "Logic", "Properties", "Primitives", "Vector", "Color", "Noise", "Fields", "String", "Geometry", "Loops", "Particles", "Texture", "Data", "Output"}) {
    auto* submenu = menu.addMenu(category); submenu->setObjectName("nodeGraphCategory_" + QString(category)); submenu->setToolTipsVisible(true); categories.push_back(submenu);
  }
  NodeGraphAddMenuCatalog catalog(*categories[10]);
  std::vector<core::PropertyGraphNode> candidates;
  // A Material graph lists only the kinds it can compile (shader-graph.md 4.1); other graphs
  // never list Material graph nodes. The single Surface Output is never added again.
  const bool material_graph = editor_.session.document().surface_materials.graph(current_->owner) != nullptr;
  const auto accepts = [material_graph](const QString& in, const QString& out) {
    return material_graph ? graph_port_accepts_shader(in, out) : graph_port_accepts(in, out);
  };
  for (const auto& type : core::kGraphNodeTypes) {
    if (material_graph ? !core::shader_graph_kind_legal(type.kind) || type.kind == core::PropertyGraphNodeKind::shader_output
                       : core::graph_is_shader(type.kind)) continue;
    if (core::graph_is_group(type.kind) || type.kind == core::PropertyGraphNodeKind::group_value) continue;
    if (core::fx_graph_node_kind(type.kind)) continue;  // FX Graph nodes live in FX Graphs only
    // Made with its member from the Image menu, beside Rasterize (addImageMenu).
    if (type.kind == core::PropertyGraphNodeKind::set_appearance) continue;
    if (type.kind == core::PropertyGraphNodeKind::loop_end || (connecting && type.kind == core::PropertyGraphNodeKind::loop_begin)) continue;
    if (type.kind == core::PropertyGraphNodeKind::viewer) {
      const auto* graph = core::node_graph(editor_.session.document(), *current_);
      if (graph && std::ranges::any_of(graph->nodes, [](const auto& node) { return node.kind == core::PropertyGraphNodeKind::viewer; })) continue;
    }
    if (type.kind == core::PropertyGraphNodeKind::primitive) {
      for (const auto& primitive : core::graph_primitive_types()) {
        core::PropertyGraphNode candidate;
        if (core::configure_graph_primitive(candidate, primitive.id)) candidates.push_back(std::move(candidate));
      }
      continue;
    }
    if (type.kind == core::PropertyGraphNodeKind::modifier) {
      for (const auto& modifier : core::graph_modifier_types()) {
        core::PropertyGraphNode candidate;
        if (core::configure_graph_modifier(candidate, modifier.id)) candidates.push_back(std::move(candidate));
      }
      continue;
    }
    if (type.kind == core::PropertyGraphNodeKind::field) {
      for (const auto& field : core::graph_field_types()) {
        core::PropertyGraphNode candidate;
        if (core::configure_graph_field(candidate, field.id)) candidates.push_back(std::move(candidate));
      }
      continue;
    }
    core::PropertyGraphNode candidate; candidate.kind = type.kind; candidate.input_values = core::graph_input_defaults(type.kind);
    core::configure_graph_group(editor_.session.document(), candidate);
    if (core::graph_is_native(candidate.kind) && !core::configure_graph_native(candidate, type.id)) continue;
    candidates.push_back(std::move(candidate));
  }
  for (auto candidate : candidates) {
    const auto& type = *core::graph_node_type(candidate.kind);
    const auto primitive = core::graph_native_type(candidate);
    std::vector<std::pair<QString, QVariant>> ports;
    if (connecting) {
      core::configure_graph_properties(editor_.session.document(), current_->owner, candidate);
      if (output) {
        auto visible = primitive ? core::graph_native_visible_properties(candidate) : std::vector<bool>{};
        const auto geometry_inputs = core::graph_native_input_count(candidate);
        visible.insert(visible.begin(), geometry_inputs, true);
        for (std::size_t port = 0; port < core::graph_input_count(candidate); ++port)
          if ((port >= visible.size() || visible[port]) && accepts(graph_input_type(candidate, port, specs), required)) {
            QString label;
            if (core::graph_is_particle(candidate.kind) && port < geometry_inputs) label = QString::fromUtf8(core::graph_particle_input_label(candidate.kind, port).data());
            else if (port < geometry_inputs) label = candidate.kind == core::PropertyGraphNodeKind::modifier ? QString::fromStdString(core::graph_modifier_input_label(candidate, port)) : candidate.kind == core::PropertyGraphNodeKind::field ? "Field Data" : candidate.kind == core::PropertyGraphNodeKind::blend_geometry ? (port == 0 ? "Source A" : "Source B") : candidate.kind == core::PropertyGraphNodeKind::cloner || candidate.kind == core::PropertyGraphNodeKind::automata || candidate.kind == core::PropertyGraphNodeKind::symmetry ? "Source" : geometry_inputs == 1 ? "Geometry" : port == 0 ? "A" : "B";
            else if (primitive && port - geometry_inputs < primitive->properties.size()) label = QString::fromStdString(primitive->properties[port - geometry_inputs].label);
            else if (port < candidate.input_properties.size()) {
              const auto spec = core::graph_socket_property(specs, candidate.input_properties[port]);
              const auto sockets = core::graph_group_sockets(editor_.session.document(), candidate, false); label = QString::fromStdString(port < sockets.size() ? sockets[port].name : spec ? spec->group + " · " + spec->label : candidate.input_properties[port]);
            } else label = QString::fromUtf8(core::graph_input_label(type.kind, port).data());
            ports.emplace_back(label, static_cast<int>(port));
          }
      } else if (type.has_output) {
        if (core::graph_has_target(type.kind)) {
          const auto outputs = core::graph_is_query(type.kind) ? core::graph_query_outputs(type.kind) : specs;
          for (const auto& spec : outputs) if (accepts(required, graph_output_type(candidate, outputs, spec.id)))
            ports.emplace_back(QString::fromStdString(spec.group + " · " + spec.label), QString::fromStdString(spec.id));
        } else if (core::graph_has_socket_controls(type.kind) && core::graph_named_outputs(type.kind)) {
          for (const auto& spec : core::graph_group_sockets(editor_.session.document(), candidate, true)) if (accepts(required, graph_output_type(candidate, {}, spec.id.text()))) ports.emplace_back(QString::fromStdString(spec.name), QString::fromStdString(spec.id.text()));
        } else if (core::graph_shader_named_outputs(type.kind)) {
          // A Material node with several results: each accepted output socket is a choice.
          for (const auto& spec : core::graph_shader_outputs(type.kind)) if (accepts(required, graph_output_type(candidate, {}, spec.id)))
            ports.emplace_back(QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size())),
                               QString::fromUtf8(spec.id.data(), qsizetype(spec.id.size())));
        } else if (accepts(required, graph_output_type(candidate))) ports.emplace_back("Output", QString{});
      }
      if (ports.empty()) continue;
    }
    auto label = primitive ? QString::fromStdString(primitive->label) : QString::fromUtf8(core::graph_family_label(type.kind).data());
    if (core::graph_has_modes(type.kind)) label += " · " + QString::fromUtf8(core::graph_mode_label(type.kind).data());
    const auto addChoice = [&](QMenu* parent, const QString& title) {
      auto* action = parent->addAction(title); action->setData(static_cast<int>(type.kind));
      action->setProperty("primitiveType", QString::fromStdString(candidate.native_type));
      if (ports.size() == 1) action->setProperty("connectionPort", ports.front().second);
      else if (ports.size() > 1) {
        auto* sockets = new QMenu(title, parent); action->setMenu(sockets);
        for (const auto& [port_label, port] : ports) {
          auto* choice = sockets->addAction(port_label); choice->setData(static_cast<int>(type.kind)); choice->setProperty("connectionPort", port);
          choice->setProperty("primitiveType", QString::fromStdString(candidate.native_type));
          connect(choice, &QAction::triggered, &menu, [&triggered, choice] { triggered = choice; });
        }
      }
      connect(action, &QAction::triggered, &menu, [&triggered, action] { triggered = action; });
      return action;
    };
    auto* action = addChoice(&menu, label); action->setVisible(false);
    action->setObjectName("nodeGraphCreate_" + QString::fromStdString(candidate.kind == core::PropertyGraphNodeKind::primitive ? "primitive_" + primitive->id : candidate.kind == core::PropertyGraphNodeKind::field || candidate.kind == core::PropertyGraphNodeKind::modifier ? candidate.native_type : std::string(type.id)));
    action->setProperty("searchTerms", label + " " + QString::fromUtf8(type.label.data()) + " " + QString::fromUtf8(core::graph_node_category(type.kind).data()));
    choices.push_back(action);
    const auto family = core::graph_node_family(type.kind);
    if (primitive || (connecting ? std::ranges::find(families, family) == families.end() : family == type.kind)) {
      families.push_back(family);
      for (auto* category : categories) if (category->title() == QString::fromUtf8(core::graph_node_category(type.kind).data())) {
        const bool modifier_node = candidate.kind == core::PropertyGraphNodeKind::modifier;
        const auto key = modifier_node ? candidate.native_type : std::string(type.id);
        auto* nested = category == categories[10] ? catalog.menu_for(key, modifier_node) : nullptr;
        auto* grouped = addChoice(nested ? nested : category, primitive ? label : QString::fromUtf8(core::graph_family_label(type.kind).data()));
        if (nested) catalog.place(key, grouped);
        grouped->setToolTip(NodeGraphAddMenuCatalog::hint(key));
        grouped->setObjectName("nodeGraphFamily_" + QString::fromUtf8(core::graph_node_type(family)->id.data()));
        break;
      }
    }
  }
  catalog.finish();
  if (!connecting || required == QStringLiteral("Image")) addImageMenu(menu, choices, triggered, categories);
  else if (required == QStringLiteral("Geometry"))
    addImageMenu(menu, choices, triggered, categories,
                 output ? ImageMenuScope::geometry_output : ImageMenuScope::geometry_input);
  const auto populated = [](const QMenu* category) { return std::ranges::any_of(category->actions(), [](const QAction* action) { return action->isVisible() && !action->isSeparator(); }); };
  for (auto* category : categories) category->menuAction()->setVisible(populated(category));
  auto* empty = menu.addAction("No compatible nodes found"); empty->setEnabled(false); empty->setVisible(connecting && choices.empty());
  connect(search, &QLineEdit::textChanged, &menu, [choices, categories, connecting, empty, populated](const QString& text) {
    const auto terms = text.simplified().split(' ', Qt::SkipEmptyParts);
    bool any{};
    for (auto* category : categories) {
      category->menuAction()->setVisible(terms.isEmpty() && populated(category)); any |= category->menuAction()->isVisible();
    }
    for (auto* action : choices) { action->setVisible(!terms.isEmpty() && std::ranges::all_of(terms, [&](const auto& term) {
      return action->property("searchTerms").toString().contains(term, Qt::CaseInsensitive);
    })); any |= action->isVisible(); }
    empty->setText(connecting ? "No compatible nodes found" : "No nodes found"); empty->setVisible(!any);
  });
  connect(search, &QLineEdit::returnPressed, &menu, [&menu, choices] { for (auto* action : choices) if (action->isVisible()) {
    menu.setActiveAction(action);
    if (auto* sockets = action->menu()) { sockets->popup(menu.mapToGlobal(menu.actionGeometry(action).topRight())); sockets->setActiveAction(sockets->actions().front()); }
    else { action->trigger(); menu.close(); }
    break;
  } });
  search->setFocus();
  const auto* chosen = menu.exec(screen.value_or(create_->mapToGlobal(QPoint{0, create_->height()})));
  if (!chosen) chosen = triggered;
  if (current_ == ref && chosen && createImageNode(*chosen, input, output, position.value_or(canvas_->insertionPosition())))
    return;
  if (current_ == ref && chosen && !chosen->menu() && chosen->data().isValid()) {
    core::PropertyGraphNode node; node.id = core::make_uuid_v7(); node.kind = static_cast<core::PropertyGraphNodeKind>(chosen->data().toInt());
    node.input_values = core::graph_input_defaults(node.kind);
    if (node.kind == core::PropertyGraphNodeKind::curve_map) node.shape_profile = core::default_curve_map_profile();
    if (core::graph_is_native(node.kind) &&
        !core::configure_graph_native(node, chosen->property("primitiveType").toString().toStdString())) return;
    node.position = position.value_or(canvas_->insertionPosition());
    if (node.kind == core::PropertyGraphNodeKind::loop_begin) {
      const auto pair = core::make_graph_loop(node.position);
      edit([&](auto& graph) { graph.nodes.push_back(pair.first); graph.nodes.push_back(pair.second); });
      canvas_->selectNodes({pair.first.id, pair.second.id}); return;
    }
    core::configure_graph_group(editor_.session.document(), node);
    core::configure_graph_properties(editor_.session.document(), current_->owner, node);
    edit([&](auto& graph) {
      graph.nodes.push_back(node);
      if (input) applyConnections(graph, {{*input, GraphOutput{node.id, chosen->property("connectionPort").toString().toStdString()}}});
      else if (output) applyConnections(graph, {{{node.id, static_cast<std::size_t>(chosen->property("connectionPort").toInt())}, output}});
    }); canvas_->selectNode(node.id);
  }
}

void NodeGraphPanel::showSocketMenu(std::optional<GraphSocket> input, std::optional<GraphOutput> output, QPoint screen) {
  const auto ref = current_;
  const auto* graph = shownGraph();
  if (!graph) return;
  std::vector<core::Uuid> neighbors;
  std::vector<GraphConnectionEdit> disconnects;
  for (const auto& node : graph->nodes) for (std::size_t port = 0; port < core::graph_input_count(node); ++port) {
    const auto source = core::graph_input(node, port); if (!source) continue;
    if ((input && *input == GraphSocket{node.id, port}) || (output && output->node == *source && output->socket == core::graph_input_output(node, port))) {
      const auto id = input ? *source : node.id;
      if (std::ranges::find(neighbors, id) == neighbors.end()) neighbors.push_back(id);
      disconnects.push_back({{node.id, port}, {}});
    }
  }
  const bool can_expose = input && !ref->path.empty() && neighbors.empty();
  if (neighbors.empty() && !can_expose) return;
  QMenu menu(this); menu.setObjectName("nodeGraphSocketMenu");
  auto* expose = can_expose ? menu.addAction("Expose as Group Input") : nullptr;
  if (expose) expose->setObjectName("nodeGraphExposeInput");
  for (const auto& id : neighbors) if (const auto* card = canvas_->nodeCard(id)) {
    auto* action = menu.addAction((input ? "Select Input Node: " : "Select Output Node: ") + node_graph_card_title(card->node()));
    action->setData(QString::fromStdString(id.text())); action->setObjectName("nodeGraphSelectConnected_" + QString::fromStdString(id.text()));
  }
  menu.addSeparator(); auto* disconnect = menu.addAction(disconnects.size() > 1 ? "Disconnect All" : "Disconnect");
  disconnect->setObjectName("nodeGraphDisconnect");
  disconnect->setEnabled(!disconnects.empty());
  const auto* chosen = menu.exec(screen);
  if (!chosen || current_ != ref) return;
  if (chosen == expose) { finishNumeric(); finish(editor_.node_graphs.expose_graph_node_input(*current_, input->node, input->port)); }
  else if (chosen == disconnect) edit([&](auto& replacement) { applyConnections(replacement, disconnects); });
  else if (chosen->data().isValid()) {
    const core::Uuid id{chosen->data().toString().toStdString()}; canvas_->selectNode(id);
    if (const auto* card = canvas_->nodeCard(id)) canvas_->ensureVisible(card->sceneBodyRect(), 32, 32);
  }
}

void NodeGraphPanel::renameNode(core::Uuid id) {
  finishNumeric();
  const auto* graph = shownGraph();
  const auto* node = graph ? core::graph_node(*graph, id) : nullptr;
  if (!node) return;
  // Parented to the panel so its rename prompt can be found by name.
  TextPromptDialog dialog(this, "Rename Node", "Name (empty uses the node type)",
      node->name.empty() ? QString::fromUtf8(core::graph_family_label(node->kind).data()) : QString::fromStdString(node->name),
      "Rename");
  dialog.setObjectName("nodeGraphRenameDialog");
  const auto ref = current_;
  if (dialog.exec() != QDialog::Accepted || current_ != ref) return;
  const auto name = dialog.text_value().trimmed().toStdString();
  edit([&](auto& replacement) { for (auto& item : replacement.nodes) if (item.id == id) item.name = name; }, true);
}

void NodeGraphPanel::showNodeMenu(const core::Uuid& id, QPoint screen, core::Point at) {
  if (!current_) return;
  finishNumeric();
  const auto* graph = shownGraph(); if (!graph) return;
  // An FX Graph's owner is its Style definition, which has no hierarchy locks
  // (effective_lock reports unknown ids as locked).
  const bool editable = fxGraph() ||
      (!editor_.session.document().effective_lock(current_->owner, core::LockScope::full_branch) &&
       !editor_.session.document().effective_lock(current_->owner, core::LockScope::transform));
  const bool selection = !canvas_->selectedNodes().empty();
  const bool instances = std::ranges::any_of(graph->nodes, [&](const auto& node) { return selected(node.id) && (!node.settings_source.empty() || node.kind == core::PropertyGraphNodeKind::group); });
  QMenu menu(this); menu.setObjectName("nodeGraphNodeMenu");
  auto* rename = menu.addAction("Rename…\tF2"); rename->setEnabled(editable && !id.empty());
  auto* view = menu.addAction("View Output\tShift+Right-click"); view->setObjectName("nodeGraphViewOutput");
  const auto* source = core::graph_node(*graph, id);
  // An FX Graph previews filter, Merge and Output nodes; its group cards have no result of their own.
  view->setEnabled(editable && source && core::graph_node_type(source->kind)->has_output &&
                   !(fxGraph() && core::graph_is_group(source->kind)));
  // A card's own override of the Node settings preference (MAT-010c); the empty-canvas menu has none.
  // An FX Graph's group cards stand for their members, not a node of their own.
  const auto shows_rows = [&](const core::PropertyGraphNode& node) {
    return graph_node_card_override_applies(node.kind) && !(fxGraph() && core::graph_is_group(node.kind));
  };
  QAction* on_card{};
  if (source) {
    menu.setToolTipsVisible(true);
    on_card = menu.addAction("Show Settings on Card");
    on_card->setObjectName("nodeGraphShowSettingsOnCard");
    on_card->setToolTip(attribute_tooltip(QStringLiteral("NodeGraphShowSettingsOnCard")));
    on_card->setCheckable(true);
    on_card->setChecked(source->settings_on_card);
    on_card->setEnabled(editable && shows_rows(*source));
  }
  menu.addSeparator();
  auto* cut = menu.addAction("Cut\tCtrl+X"); cut->setEnabled(editable && selection);
  auto* copy = menu.addAction("Copy\tCtrl+C"); copy->setEnabled(selection);
  auto* paste = menu.addAction("Paste\tCtrl+V"); paste->setEnabled(editable && !clipboard_.nodes.empty());
  auto* duplicate = menu.addAction("Duplicate\tCtrl+D"); duplicate->setEnabled(editable && selection);
  menu.addSeparator();
  auto* instance = menu.addAction("Instance"); instance->setEnabled(editable && selection && !fxGraph());
  auto* unique = menu.addAction("Make Unique"); unique->setEnabled(editable && instances && !fxGraph());
  addGroupActions(menu, id);
  menu.addSeparator();
  auto* remove = menu.addAction("Delete\tDelete"); remove->setEnabled(editable && selection);
  const auto ref = current_;
  const auto* chosen = menu.exec(screen);
  if (!chosen || current_ != ref) return;
  finishNumeric();
  if (chosen == rename) renameNode(id);
  else if (chosen == view && fxGraph()) previewFxNode(id);
  else if (chosen == view) finish(editor_.node_graphs.view_graph_node(*current_, id));
  else if (chosen == on_card) {
    // Every selected card it applies to takes the clicked card's new state, in one undo step.
    std::vector<core::Uuid> ids;
    if (const auto* shown = shownGraph())
      for (const auto& node : shown->nodes)
        if ((node.id == id || selected(node.id)) && shows_rows(node)) ids.push_back(node.id);
    finish(editor_.node_graphs.set_graph_nodes_settings_on_card(*current_, ids, on_card->isChecked()));
  }
  else if (chosen == cut) { if (copyNodes()) deleteNodes(); }
  else if (chosen == copy) copyNodes();
  else if (chosen == paste) pasteNodes(at);
  else if (chosen == duplicate || chosen == instance) duplicateNodes(canvas_->selectedNodes(), {24, 24}, chosen == instance);
  else if (chosen == unique) finish(editor_.node_graphs.make_graph_nodes_unique(*current_, canvas_->selectedNodes()));
  else if (chosen == remove) deleteNodes();
}

void NodeGraphPanel::showGraphMenu(QPoint screen) {
  finishNumeric(); QMenu menu(this); menu.setObjectName("nodeGraphMenu"); menu.setToolTipsVisible(true);
  const bool top = current_ && current_->path.empty();
  menu.addAction(add_graph_);
  auto* duplicate = menu.addAction("Duplicate Graph"); duplicate->setObjectName("nodeGraphDuplicate"); duplicate->setEnabled(top);
  // An FX Graph is deleted on its FX card, so the menu has no Delete Graph for it.
  auto* remove = menu.addAction("Delete Graph"); remove->setObjectName("nodeGraphDelete");
  remove->setEnabled(top); remove->setVisible(!fxGraph());
  menu.addSeparator();
  auto* copy_nodes = menu.addAction("Copy Nodes\tCtrl+C"); copy_nodes->setEnabled(current_ && !canvas_->selectedNodes().empty());
  auto* paste_nodes = menu.addAction("Paste Nodes\tCtrl+V"); paste_nodes->setEnabled(current_ && !clipboard_.nodes.empty());
  auto* frame = menu.addAction("Frame Selection\tF"); frame->setEnabled(current_.has_value());
  menu.addSeparator();
  auto* copy = menu.addAction("Copy Graph to Selected Object");
  auto* move = menu.addAction("Move Graph to Selected Object");
  const auto destination = editor_.session.selection().primary;
  copy->setEnabled(top && destination.has_value()); move->setEnabled(top && destination && *destination != current_->owner);
  const auto* chosen = menu.exec(screen);
  if (!chosen || chosen == add_graph_) return;
  if (chosen == copy_nodes) copyNodes();
  else if (chosen == paste_nodes) pasteNodes();
  else if (chosen == frame) canvas_->frameAll(true);
  else if (chosen == remove) finish(editor_.node_graphs.remove_node_graph(*current_));
  else if (chosen == duplicate || chosen == copy || chosen == move) {
    const auto target = chosen == duplicate ? current_->owner : *destination;
    const auto result = editor_.node_graphs.transfer_node_graph(*current_, target, chosen != move);
    if (result.ok) { const auto* owner = editor_.session.document().object_of(target); current_ = core::NodeGraphRef{target, owner->node_graphs.back().id}; }
    finish(result);
  }
}

void NodeGraphPanel::applyConnections(core::NodeGraphTag& graph, const std::vector<GraphConnectionEdit>& edits) {
  for (const auto& connection : edits) {
    // A Field socket not yet added (graph_fx_field_sockets) is added by its connection.
    const auto* target = core::graph_node(graph, connection.input.node);
    // An FX setting's socket not yet added (MAT-010b): a value wire there adds its parameter socket.
    if (target && core::fx_graph_member_node(target->kind))
      if (const auto field = fxRowParameter(connection.input); !field.empty()) {
        if (!connection.source) continue;
        const auto refusal = core::connect_fx_graph_parameter(graph, target->id, field, connection.source->node,
                                                              connection.source->socket);
        if (!refusal.empty()) failed_(QString::fromStdString(refusal));
        continue;
      }
    if (connection.source && target && (core::fx_graph_member_node(target->kind) || core::graph_node_takes_fields(*target))) {
      const auto sockets = core::graph_fx_field_sockets(graph, *target);
      const auto socket = std::ranges::find(sockets, connection.input.port, &core::GraphFxFieldSocket::port);
      if (socket != sockets.end() && !socket->exists) {
        (void)core::connect_graph_fx_field(graph, target->id, socket->field, connection.source->node, connection.source->socket);
        continue;
      }
    }
    for (auto& node : graph.nodes) if (node.id == connection.input.node) {
    node.inputs.resize(std::max(node.inputs.size(), connection.input.port + 1));
    node.inputs[connection.input.port] = connection.source ? std::optional{connection.source->node} : std::nullopt;
    node.input_outputs.resize(node.inputs.size());
    node.input_outputs[connection.input.port] = connection.source ? connection.source->socket : "";
    }
  }
}

void NodeGraphPanel::finishNumeric() {
  numeric_edit_.commit();
}

void NodeGraphPanel::finish(const core::ActionResult& result) { if (!result.ok) failed_(QString::fromStdString(result.message)); changed_(); refresh(); }

}  // namespace vecto::ui::windows
