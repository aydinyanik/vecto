#pragma once
// Node graph commands: Node FX graph tags on objects, graph node editing, groups and presets, and the
// graph viewport preview.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/noise.hpp"
#include "vecto/core/property_link.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// Owned by Editor as `node_graphs`; borrows the owning Editor, which outlives it.
class NodeGraphCommands final {
 public:
  explicit NodeGraphCommands(EditorCore& editor) noexcept : editor_(editor) {}
  NodeGraphCommands(const NodeGraphCommands&) = delete;
  NodeGraphCommands& operator=(const NodeGraphCommands&) = delete;
  ActionResult add_node_graphs();
  [[nodiscard]] const GraphEvaluation& graph_evaluation() const noexcept;
  // `selected`: the graph's other selected nodes, which the node's canvas handles edit with it.
  void set_graph_viewport_node(std::optional<GraphNodeRef>, std::vector<Uuid> selected = {});
  void refresh_graph_viewport_preview();
  [[nodiscard]] const std::optional<GraphViewportPreview>& graph_viewport_preview() const noexcept;
  [[nodiscard]] GraphFieldPtr graph_viewport_field() const noexcept;
  [[nodiscard]] bool graph_viewport_property_editable(std::string_view) const;
  [[nodiscard]] std::optional<AnimationPropertyAddress> graph_viewport_property_address(std::string_view) const;
  ActionResult stream_graph_viewport_properties(const std::vector<PropertyEdit>&);
  ActionResult replace_node_graph(const NodeGraphRef&, NodeGraphTag, bool presentation_only = false);
  ActionResult view_graph_node(const NodeGraphRef&, const Uuid& node, std::string socket = {});
  ActionResult remove_node_graph(const NodeGraphRef&);
  ActionResult edit_graph_values(const std::vector<AnimationPropertyAddress>&, AnimationValue);
  ActionResult edit_graph_noise(const NodeGraphRef&, const std::vector<Uuid>& nodes, const ScalarNoiseProperties&);
  ActionResult transfer_node_graph(const NodeGraphRef&, const Uuid& destination, bool copy);
  // Node FX stack: graph tags on one object evaluate top to bottom.
  ActionResult move_node_graph(const NodeGraphRef&, std::size_t index);
  ActionResult instance_node_graph(const NodeGraphRef&, const Uuid& destination);
  ActionResult make_node_graph_unique(const NodeGraphRef&);
  ActionResult apply_node_preset(const std::vector<AnimationPropertyAddress>&, std::string_view preset, bool component_only = false);
  // Link Property (LINK-001): a link tag per target property, with no source yet.
  ActionResult link_property(const std::vector<AnimationPropertyAddress>& targets);
  // Rewire links. Each driven property keeps its current value: the offset goes into
  // the Curve Map's Output range (a whole-vector link's Offset, per axis). A source pick
  // also picks its default property.
  ActionResult set_link_source(const std::vector<NodeGraphRef>& links, std::optional<Uuid> source);
  ActionResult set_link_source_property(const std::vector<NodeGraphRef>& links, const std::string& property);
  ActionResult set_link_mode(const std::vector<NodeGraphRef>& links, PropertyLinkMode mode);
  // Output range back to the Input range and a whole-vector link's Offset to zero (the
  // property snaps to the mapped source).
  ActionResult reset_link_offsets(const std::vector<NodeGraphRef>& links);
  // Swap endpoints, retaining mapping and animation; move the tag to its new destination.
  ActionResult reverse_property_links(const std::vector<NodeGraphRef>& links);
  // Removes the link tags; each property returns to its own value.
  ActionResult disconnect_property_links(const std::vector<NodeGraphRef>& links);
  // `origin` is the document the nodes were copied from; FX Graph nodes copy their member
  // FX from it (null: the current document).
  ActionResult paste_graph_nodes(const NodeGraphRef&, NodeGraphTag fragment, std::vector<AnimationTrack>,
      std::vector<NodeGraphTag> definitions = {}, std::vector<AnimationTrack> definition_tracks = {},
      const Document* origin = nullptr);
  ActionResult duplicate_graph_nodes(const NodeGraphRef&, const std::vector<Uuid>&, Point offset, bool instance);
  ActionResult make_graph_nodes_unique(const NodeGraphRef&, const std::vector<Uuid>&);
  // "Show Settings on Card" (MAT-010c): display state of the nodes' cards, one undo step.
  ActionResult set_graph_nodes_settings_on_card(const NodeGraphRef&, const std::vector<Uuid>&, bool on_card);
  ActionResult group_graph_selection(const NodeGraphRef&, const std::vector<Uuid>&, std::string name = "Node Group");
  ActionResult ungroup_graph_selection(const NodeGraphRef&, const std::vector<Uuid>&);
  ActionResult add_graph_group(const NodeGraphRef&, const Uuid& definition, Point position);
  ActionResult expose_graph_node_input(const NodeGraphRef&, const Uuid&, std::size_t port);
  ActionResult expose_graph_node_output(const NodeGraphRef&, const Uuid&, std::string socket = {});
  // Profile targets carry the owner and its full node-profile name, permitting
  // simultaneous edits of different graph nodes on the same owner.
  ActionResult set_graph_profiles(const std::vector<AnimationPropertyAddress>& targets,
      const std::vector<SplineProfilePoint>& points, bool replace_values = false);
 private:
  ActionResult rewire_links(const std::vector<NodeGraphRef>&, std::string label,
                            const std::function<bool(const Document&, const Uuid& owner, PropertyLink&)>& edit);
  // Paste and duplicate in an FX Graph: copies the nodes' member FX from `source` (a Style
  // definition) and value nodes from its FX Graph `source_graph`, with new ids and their
  // animation, as one undo step.
  ActionResult copy_fx_graph_nodes(const Document& origin, const Uuid& source, const Uuid& source_graph,
                                   const NodeGraphRef& target, const std::vector<PropertyGraphNode>& nodes,
                                   Point offset, std::string label);
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
