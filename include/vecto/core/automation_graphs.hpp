#pragma once
#include "vecto/core/automation_particles.hpp"
// API-020 node graphs (docs/slices/API-020-graphs.md): the node catalog, a side-effect free describe of the graph
// tags on explicit objects, and graph edits through the desktop's NodeGraphCommands over explicit graph refs and
// node IDs (never the graph editor's current graph or node selection).
#include "vecto/core/animation.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_arrange.hpp"
#include "vecto/core/property_link.hpp"
#include "vecto/core/data_link.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
struct ImageIntent;
inline constexpr std::size_t kGraphTargets = 16, kGraphValueTargets = 64, kGraphDescribedGraphs = 64,
                             kGraphDescribedNodes = 512, kGraphNodeParameters = 64, kGraphConnections = 64,
                             kGraphEditNodes = 256, kGraphCatalogKinds = 32, kGraphNameBytes = 256,
                             kGraphListParameters = 4096;  // a Field/Effector List: every item setting

// One creatable node: `node` is the add menu's configured candidate (no ID, no owner-dependent sockets).
struct GraphCatalogEntry final {
  std::string kind, type, label, family;
  PropertyGraphNode node;
};
[[nodiscard]] std::vector<GraphCatalogEntry> graph_catalog();

// Graph refs as the protocol names them: the owner object, the tag and the group nodes entered.
struct GraphRefSpec final {
  std::string owner, graph;
  std::vector<std::string> path;
};
struct GraphParameterDescription final {
  Uuid owner;  // the animation owner: the object, or the group definition for group contents
  std::string property, field;
  AnimationValueType type{AnimationValueType::number};
  AnimationValue value{0.0};
  bool animated{};
};
struct GraphNodeDescription final {
  const PropertyGraphNode* node{};  // valid until the next document edit
  std::vector<GraphParameterDescription> parameters;
};
struct GraphDescription final {
  NodeGraphRef ref;
  const NodeGraphTag* graph{};  // valid until the next document edit
  std::size_t index{};
  bool enabled{true}, truncated{};
  std::optional<PropertyLink> link;
  std::vector<GraphNodeDescription> nodes;
  std::vector<std::pair<Uuid, std::string>> diagnostics;  // node, message
  // A Material's graph (shader-graph.md 12): its compiled program's use of the limits (6.7);
  // absent for other graphs. Compile problems are in `diagnostics`.
  struct MaterialProgram final {
    bool varying{};  // false: every output is one value, rendered without a program
    // The graph has a Particle Info node (5.3, D11): it reads particle data where particles use
    // it and its stated defaults elsewhere.
    bool reads_particles{};
    std::size_t instructions{}, registers{}, pool_rows{};
  };
  std::optional<MaterialProgram> material;
};
struct GraphTargetDescription final {
  Uuid id;
  std::vector<GraphDescription> graphs;
  bool truncated{};
};
struct GraphDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<GraphTargetDescription> targets;
  std::vector<GraphDescription> graphs;
  AutomationState state;
};

enum class GraphEditKind {
  add_graph, apply_preset, remove_graph, move_graph, transfer_graph, instance_graph, make_graph_unique,
  add_node, rename_node, set_settings_on_card, set_image_output, set_graph_output, set_image_source,
  set_reference,
  add_material_channel, move_image_output, delete_nodes, duplicate_nodes, make_nodes_unique, arrange_nodes, group_nodes, ungroup_nodes, add_group,
  expose_input, expose_output, add_list_item, remove_list_item, move_list_item, set_gradient, set_texture_source,
  calculate_texture_frames, reload_texture, connect, disconnect, set_values, link, link_source, link_source_property, link_mode,
  link_reset, unlink, link_reverse, link_data
};
struct GraphAddressSpec final {
  std::string target, property;
};
// An input port by index or by Write/Read Property socket ID; `source` empty disconnects.
struct GraphConnectionSpec final {
  std::string node;
  std::optional<std::size_t> port;
  std::string property, source, socket;
};
// The canvas's port-type rule, supplied by the desktop (it lives with the graph editor's socket types).
// Returns an error message when `source`'s `socket` may not feed `node`'s input `port`.
using GraphPortCheck = std::function<std::optional<std::string>(const Document&, const Uuid& owner,
    const PropertyGraphNode& node, std::size_t port, const PropertyGraphNode& source, std::string_view socket)>;
struct GraphEditRequest final {
  GraphEditKind kind{GraphEditKind::add_graph};
  std::vector<std::string> targets;          // add_graph: objects
  std::vector<GraphAddressSpec> addresses;   // apply_preset/link/set_values
  std::vector<GraphRefSpec> graphs;          // graph kinds: exactly one; link kinds: 1-16 link graphs
  std::vector<std::string> nodes;            // node kinds
  std::vector<GraphConnectionSpec> connections;  // connect/disconnect
  std::string kind_id, type, name, preset, destination, socket, property;
  std::string item;                          // remove_list_item/move_list_item: the list item's ID
  std::optional<std::string> source;         // link_source (empty: none)
  std::optional<Point> position;             // add_node/add_group; duplicate_nodes: offset
  std::optional<std::size_t> index;          // move_graph; expose_input: port
  std::optional<AnimationValue> value;       // set_values; set_settings_on_card: a Boolean
  PropertyLinkMode mode{PropertyLinkMode::replace};
  // link_data (data-sources.md 8): the Data Table settings of the new links on `addresses`;
  // `data_rows_per_object` gives each object the next row in Object Manager order.
  DataLinkSettings data_link;
  bool data_rows_per_object{};
  // Fixed Row off (data-sources.md 9.8): each clone reads its row through a Data Source Field.
  bool data_rows_per_clone{};
  bool flag{};                               // apply_preset: component_only; transfer: copy; duplicate: instance
  std::optional<std::string> interpretation;  // set_image_output: "color", "data" or "data_rgb"
  std::optional<bool> main;                   // set_image_output: true makes it the graph's Main output
  std::optional<int> precision;               // set_image_output: a Data output's storage, 8 or 16 bits
  std::optional<std::string> normal;          // set_image_output: a Material Normal channel's convention, opengl or directx
                                              // (set_image_source takes `interpretation` too)
  std::optional<std::string> attribute;       // set_image_source: the attribute a Rasterize Attribute node draws
  // set_reference: the object a node reads (its Reference row). `reference_object` makes the
  // reference absolute (an object ID; empty clears it); `reference_path` makes it owner-relative
  // ("Owner", "Owner/Parent", "Owner/Child(\"Name\")"). Exactly one is given.
  std::optional<std::string> reference_object, reference_path;
  GraphPortCheck accepts;                    // connect: optional port-type rule
  GraphNodeExtentOf extent;                  // arrange_nodes: card sizes (the desktop's card estimate)
  GraphArrangeOptions arrange;               // arrange_nodes: the editor grid and its Snap to Grid
  // set_gradient: a Gradient Ramp's stops (shader-graph.md 12); an id keeps that stop.
  std::vector<ParticleGradientStop> stops;
  // set_texture_source: an Image or Canvas Texture node's source (shader-graph.md 12).
  // `texture_kind` is "none", "image", "artboard", "group", "material_channel" or "imported"; the
  // object is `texture_target`, a Material object's channel `texture_channel`, and for "imported"
  // the glTF reference Image whose texture `texture_index` it reads. A group takes its evaluated
  // bounds, so setting the same group again refreshes them.
  std::string texture_kind, texture_target, texture_channel;
  std::uint32_t texture_index{};
  // set_texture_source with texture_kind image and a file instead of an Image: the prepared file
  // (the desktop reads and checks it), stored as a hidden document Image.
  std::shared_ptr<const ImageIntent> texture_file;
  // reload_texture: reads an Image Texture's file again (the desktop's image preparation).
  std::function<ImageIntent(const std::string& path, bool embedded)> prepare_texture;
};
struct GraphEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> created;  // graph tags, nodes or the list item the edit added
  std::vector<Uuid> selection;
  bool committed{}, history_recorded{};
  std::string label, message;
  AutomationState state;
};
}  // namespace vecto::core
