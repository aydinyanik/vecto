#pragma once
#include "vecto/core/animation.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_native.hpp"
#include <QtWidgets/QWidget>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class QVBoxLayout;
namespace vecto::ui::windows {
class AssignmentControls;
class NodeGraphNativeControls;
class NodeGraphNativeRow;

// Whether Attributes shows the settings of a selected node of `kind`, in both Node settings
// modes: every painted card kind (MAT-010a, MAT-010b2) but an FX's own nodes, whose page is
// the FX inspector.
[[nodiscard]] bool graph_node_settings_in_attributes(core::PropertyGraphNodeKind kind);
// Whether a card of `kind` turns compact (a one-line summary, no setting rows) while Node
// settings is In Attributes: every kind whose settings Attributes shows. Sockets stay; a
// setting's socket stays while it is wired; list cards keep their items and Add.
[[nodiscard]] bool graph_node_card_compact(core::PropertyGraphNodeKind kind);
// Whether "Show Settings on Card" (MAT-010c) changes a card of `kind`: a card In Attributes
// makes compact, or an FX node, whose card rows only show On nodes.
[[nodiscard]] bool graph_node_card_override_applies(core::PropertyGraphNodeKind kind);
// The graph nodes whose settings Attributes shows now: the session's graph node selection, in
// either Node settings mode, while its graph and first node exist, the node's kind
// shows its settings there and the graph's owner is the primary selection.
[[nodiscard]] std::optional<core::GraphNodeSelection> attribute_graph_nodes(core::EditorServices& editor);

// The Attributes page of the selected graph nodes: the same setting rows as their cards
// (keying, reset and multi-editing across every selected node of the type). Noise, list,
// socket and group nodes list their card's row model (MAT-010b2) with its groups as titles;
// Noise's Remap curve and vector math's components use the card's own controls.
// A Primitive node with wired Fields also has its Fields list (MAT-012b), the shared Field
// layer controls, which the Attributes panel shows as a peer Fields tab.
class NodeGraphNodeAttributes final : public QWidget {
 public:
  NodeGraphNodeAttributes(core::EditorServices& editor, std::function<void()> changed,
                          std::function<void(QString)> failed, QWidget* parent);
  void refresh();
  // The shown node's card title, for the tab.
  [[nodiscard]] QString title() const;
  // The shown Primitive node's Fields list, for a peer Fields tab; null while no Field is wired
  // into it (MAT-012b).
  [[nodiscard]] QWidget* fieldsPage() const;
  // That list's widget, shown or not, for the panel's refresh routing.
  [[nodiscard]] QWidget* fieldsList() const;
  // An Image Texture's Mapping and Timing settings, peer tabs of its page; null for other nodes.
  [[nodiscard]] QWidget* mappingPage() const;
  [[nodiscard]] QWidget* timingPage() const;

 private:
  void rebuild(const core::GraphNodeSelection& selection, const core::PropertyGraphNode& node);
  // The card row model of Noise, list, socket, group and query nodes (MAT-010b2).
  void buildCardRows(const core::PropertyGraphNode& node);
  // A setting row at `at` of `target` (the page itself when null).
  NodeGraphNativeRow* addRow(const core::PropertyGraphNode& node, core::NativeGraphProperty spec, const QString& help,
                             int& at, QVBoxLayout* target = nullptr);
  void addExtra(QWidget* widget, std::function<void(const core::PropertyGraphNode&)> refresh, int& at);
  // An Image Texture's pages: Source, file and image settings here, Mapping and Timing on
  // their own tabs.
  void buildImageTexture(const core::GraphNodeSelection& selection, const core::PropertyGraphNode& node);
  // The file path (typed or browsed to replace the file) with Browse and Reload.
  QWidget* textureFileRow(const core::Uuid& material, const std::vector<core::Uuid>& nodes);
  // A reference or query node's object reference, edited across the selected nodes.
  void addReference(const core::PropertyGraphNode& node, int& at);
  // The selected nodes of `kind` in the shown graph.
  [[nodiscard]] std::vector<core::Uuid> selectedOfKind(core::PropertyGraphNodeKind kind) const;
  // Replaces the shown graph after `edit` (structure rows).
  void editGraph(const std::function<void(core::NodeGraphTag&)>& edit);
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::string_view field) const;
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  std::optional<core::GraphNodeSelection> selection_;
  std::string structure_;
  QString title_;
  NodeGraphNativeControls* native_{};
  AssignmentControls* fields_{};
  QWidget* mapping_{};
  QWidget* timing_{};
  QVBoxLayout* mapping_layout_{};
  QVBoxLayout* timing_layout_{};
  bool image_pages_{};
  std::vector<NodeGraphNativeRow*> rows_;
  // Titles and card controls of the row model, with their refresh from the shown node.
  std::vector<QWidget*> extras_;
  std::vector<std::function<void(const core::PropertyGraphNode&)>> refreshers_;
};
}  // namespace vecto::ui::windows
