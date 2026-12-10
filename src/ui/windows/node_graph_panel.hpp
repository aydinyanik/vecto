#pragma once
#include "vecto/core/fx_branch_source.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "node_graph_canvas.hpp"
#include "node_graph_viewer.hpp"
#include "component_animation_controls.hpp"
#include "node_graph_native_controls.hpp"
#include "node_graph_vector_controls.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLineEdit>
#include "product_dialog.hpp"
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidgetAction>

#include <memory>
#include <utility>

namespace vecto::ui::windows {
class NodeGraphPanel final : public QWidget {
 public:
  NodeGraphPanel(core::EditorServices& editor, std::function<void()> changed,
      std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~NodeGraphPanel() override;
  void setGraph(core::NodeGraphRef ref);
  // FX Graph: the Viewer gesture previews a node's result on the canvas (FX stage preview).
  std::function<void(const core::FxBranchSource&)> fxStagePreviewRequested;
  void focusCanvas();
  // Vertical extent of the toolbar's buttons within the panel, so host chrome beside
  // the toolbar can centre its icons on the same row.
  [[nodiscard]] std::pair<int, int> toolbarButtonSpan() const;
  // Select and frame one node of the current graph (Node FX navigation).
  void revealNode(const core::Uuid& id);
  // Select one node when this editor shows graph `ref`; the view stays where it is.
  void selectNodeIn(const core::NodeGraphRef& ref, const core::Uuid& id);
  NodeGraphViewer* viewer() const;
  void deleteNodes();
  void refresh();
 private:
  friend class NodeGraphPanelFields;
  QPushButton* button(QHBoxLayout* layout, const char* label, const char* id, std::function<void()> action);
  static void set_menu_chevron(QPushButton& button);
  bool selected(const core::Uuid& id) const;
  std::vector<core::AnimationPropertyAddress> enabledAddresses() const;
  std::vector<core::AnimationPropertyAddress> valueAddresses(const core::Uuid& id, std::size_t port) const;
  std::vector<core::AnimationPropertyAddress> cardAddresses(const core::Uuid& id, std::string_view field) const;
  std::vector<core::AnimationPropertyAddress> parameterAddresses(const core::Uuid& id, std::string_view field) const;
  void bindNode(NodeGraphNode* card);
  void refreshFields();
  void updateViewportPreview();
  void showEvent(QShowEvent*) override;
  void hideEvent(QHideEvent*) override;
  void showAddMenu(std::optional<GraphSocket> input = {}, std::optional<GraphOutput> output = {},
      std::optional<QPoint> screen = {}, std::optional<core::Point> position = {});
  void showSocketMenu(std::optional<GraphSocket> input, std::optional<GraphOutput> output, QPoint screen);
  // FX Graph (node_graph_panel_fx.cpp): the graph of an FX Graph effect.
  bool fxGraph() const;
  // The object the FX Graph is previewed on: the selected owner of its Style, else the first.
  std::optional<core::Uuid> fxPreviewOwner() const;
  void previewFxNode(const core::Uuid& node);
  void selectFxGraphMember();
  void showFxAddMenu(std::optional<GraphSocket> input, std::optional<GraphOutput> output,
                     std::optional<QPoint> screen, std::optional<core::Point> position);
  // An object's own graph (node_graph_panel_image.cpp): its Add menu has an Image section,
  // and selecting an FX node shows that FX's settings in the inspector.
  bool objectGraph() const;
  // The graph inside a Node Group placement. Its Add menu offers the member nodes a group may
  // hold (Rasterize and Set Appearance), whose fills and strokes belong to the group's definition:
  // `memberGraph` names that definition, or the object's graph outside a group.
  bool groupGraph() const;
  std::optional<core::NodeGraphRef> memberGraph() const;
  // Which Image section nodes the Add menu offers: all of them, or only those that fit a
  // dragged Geometry wire (from a Geometry output, or into a Geometry input).
  enum class ImageMenuScope { all, geometry_output, geometry_input };
  void addImageMenu(QMenu& menu, std::vector<QAction*>& choices, QAction*& triggered, std::vector<QMenu*>& categories,
                    ImageMenuScope scope = ImageMenuScope::all);
  // Creates the Image section node `chosen` names, wired to the dragged `input` or `output`;
  // false when `chosen` is not an Image section choice.
  bool createImageNode(const QAction& chosen, std::optional<GraphSocket> input, std::optional<GraphOutput> output,
                       core::Point position);
  void selectGraphFxMember();
  // An object dropped on an object's own graph offers its properties or its image (Object
  // Image) in a popup; returns false when only its properties apply (any other graph).
  bool offerObjectDrop(const core::Uuid& target, core::Point position, QPoint screen);
  // The dropped object's properties as a node, and its image as an Object Image node.
  void dropObjectProperties(const core::Uuid& target, core::Point position);
  void dropObjectImage(const core::Uuid& target, core::Point position);
  // Adds value node `kind` to the FX Graph, wired to the dragged `input` or `output` if any.
  void addFxValueNode(core::PropertyGraphNodeKind kind, std::optional<GraphSocket> input,
                      std::optional<GraphOutput> output, std::optional<core::Point> position);
  // A value wire (or the Input node's "+ Control") dropped on FX node `node`: lists the
  // parameters it can drive (or expose) and applies the choice.
  void showFxParameterMenu(const GraphOutput& source, const core::Uuid& node, QPoint screen);
  // Node settings In Attributes (node_graph_panel_settings.cpp, MAT-010): a value wire dropped
  // on a compact geometry card picks the setting it drives, and selected geometry or value
  // nodes show their settings in Attributes.
  void showSettingMenu(const GraphOutput& source, const core::Uuid& node, QPoint screen);
  void selectGraphNodes();
  // Field sockets of FX nodes (node_graph_panel_field_sockets.cpp, procedural-materials.md MAT-012).
  // Lists FX node `node`'s Field sockets; the chosen parameter, or empty when dismissed.
  std::string chooseFieldSocket(const core::Uuid& node, QPoint screen);
  // Field `source` dropped on `node` off its sockets: wires it into the chosen socket, moving
  // the source beside the card when `move`.
  void offerFieldSockets(const GraphOutput& source, const core::Uuid& node, bool move, QPoint screen);
  // A Field from the Object Manager dropped on `node`: an Object Properties node reading it,
  // left of the card, wired into socket `port` (or the chosen one).
  void dropFieldObject(const core::Uuid& field, const core::Uuid& node, std::optional<std::size_t> port, QPoint screen);
  // Wires from "+ Control" expose the parameter socket they reach; true when `edits` had one.
  bool exposeFxConnections(const std::vector<GraphConnectionEdit>& edits);
  // The FX setting whose socket, not yet added, is `input` (a socket left of an FX card row,
  // MAT-010b); empty for any other input.
  std::string fxRowParameter(const GraphSocket& input) const;
  bool copyNodes();
  void pasteNodes(std::optional<core::Point> position = {});
  void selectNodesFrom(std::size_t count);
  void duplicateNodes(std::vector<core::Uuid> ids, core::Point offset, bool instance);
  void renameNode(core::Uuid id);
  void showNodeMenu(const core::Uuid& id, QPoint screen, core::Point at);
  void showGraphMenu(QPoint screen);
  void setupGroups(QVBoxLayout* layout);
  void setupLists();
  void refreshGroups();
  std::vector<QString> groupPathNames() const;
  void groupSelection();
  void ungroupSelection();
  void enterGroup(const core::Uuid& id);
  void leaveGroup();
  void editGroupInterface();
  void addGroupActions(QMenu& menu, const core::Uuid& id = {});
  void bindGroupNode(NodeGraphNode* card);
  void changeGroupProperty(const core::Uuid& id, int property);
  void stampGroupCards(core::NodeGraphTag& graph);
  void copyGroupDefinitions();
  void applyConnections(core::NodeGraphTag& graph, const std::vector<GraphConnectionEdit>& edits);
  // FX Graph node groups (node_graph_panel_fx_groups.cpp, fx_graph_groups.hpp): an FX Graph
  // with groups, or inside one, shows the view of its current level; edits fold back.
  bool fxGrouped() const;
  const core::NodeGraphTag* shownGraph(bool displayed = false) const;
  void editFxView(const std::function<void(core::NodeGraphTag&)>& edit, bool presentation);
  std::vector<QString> fxGroupPathNames() const;
  void editFxGroupInterface();
  // A wire dragged from a Group Input or group card output, as the flat output it reads.
  std::optional<GraphOutput> fxFlatOutput(const std::optional<GraphOutput>& output) const;
  template<class Edit> void edit(Edit edit, bool presentation = false) {
    finishNumeric(); if (!current_) return;
    if (fxGrouped()) { editFxView(edit, presentation); return; }
    const auto* graph = core::node_graph(editor_.session.document(), *current_); if (!graph) return;
    auto replacement = *graph; edit(replacement); finish(editor_.node_graphs.replace_node_graph(*current_, std::move(replacement), presentation));
  }
  void finishNumeric();
  void finish(const core::ActionResult& result);
  core::EditorServices& editor_;
  core::GraphEvaluationCache inspection_cache_;
  std::function<void()> changed_; std::function<void(QString)> failed_;
  std::optional<core::NodeGraphRef> current_;
  NodeGraphCanvas* canvas_{}; QComboBox* graphs_{};
  QAction* add_graph_{};
  NodeGraphViewer* viewer_{};
  std::uint64_t group_schema_revision_{};
  QPushButton *create_{}, *groups_{}, *up_{}, *frame_selected_{}; MixedStateCheckBox* enabled_{};
  AnimationKeyButton* enabled_key_{};
  QPointer<ui::ScrubbableDoubleSpinBox> numeric_field_;
  bool refreshing_{};
  EditGesture numeric_edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { numeric_field_.clear(); }};
  struct FxView final { core::NodeGraphTag source, view; std::vector<core::Uuid> path; bool valid{}; };
  mutable FxView fx_views_[2];  // authored and displayed
  inline static core::NodeGraphTag clipboard_;
  inline static std::vector<core::AnimationTrack> clipboard_tracks_;
  inline static std::vector<core::NodeGraphTag> clipboard_groups_;
  inline static std::vector<core::AnimationTrack> clipboard_group_tracks_;
  // Nodes copied from an FX Graph: the document they came from, so a paste copies their
  // member FX even after a Cut.
  inline static std::shared_ptr<const core::Document> clipboard_document_;
};
} // namespace vecto::ui::windows
