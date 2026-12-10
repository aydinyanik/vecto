#pragma once
// FX Graph (docs/features/fx-graph.md): one FX item in a Style's stack whose filters are
// the nodes of an image graph. The container entry (EffectType::fx_graph) owns the graph;
// every filter node is an ordinary effect entry whose `group` is the container's id, and
// whose node has the member's id (one node per member, one member per node).

#include "vecto/core/animation.hpp"
#include "vecto/core/appearance.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {

class Document;

// The Input node's two named outputs.
inline constexpr std::string_view kFxGraphInput = "input";
inline constexpr std::string_view kFxGraphOriginal = "original";
// The Input node's "+ Control" output: dropped on a parameter, it exposes that parameter as
// a new control (no wire keeps it).
inline constexpr std::string_view kFxGraphNewControl = "new-control";
// Merge's image inputs.
inline constexpr std::size_t kFxGraphMergeBack = 0;
inline constexpr std::size_t kFxGraphMergeFront = 1;
// Repeat Begin's outputs (docs/features/fx-graph.md, section 17): the zone's input on every
// pass, the preceding pass's result (the zone's input on the first pass) and the zero-based
// pass number (a value output).
inline constexpr std::string_view kFxGraphRepeatImage = "image";
inline constexpr std::string_view kFxGraphRepeatPrevious = "previous";
inline constexpr std::string_view kFxGraphRepeatIteration = "iteration";
// A Switch node's image inputs (A to D).
inline constexpr std::size_t kFxGraphSwitchInputs = 4;

[[nodiscard]] constexpr bool fx_graph_node_kind(PropertyGraphNodeKind kind) noexcept {
  return kind == PropertyGraphNodeKind::fx_input || kind == PropertyGraphNodeKind::fx_output ||
         kind == PropertyGraphNodeKind::fx_stage || kind == PropertyGraphNodeKind::fx_merge ||
         kind == PropertyGraphNodeKind::fx_repeat_begin || kind == PropertyGraphNodeKind::fx_rasterize;
}
// Nodes that stand for a member effect entry.
[[nodiscard]] constexpr bool fx_graph_member_node(PropertyGraphNodeKind kind) noexcept {
  return kind == PropertyGraphNodeKind::fx_stage || kind == PropertyGraphNodeKind::fx_merge ||
         kind == PropertyGraphNodeKind::fx_rasterize;
}
// Object-graph nodes that own a member effect entry with the node's id: the image member nodes
// and Set Appearance, a geometry node whose member holds its fills and strokes.
[[nodiscard]] constexpr bool graph_member_node(PropertyGraphNodeKind kind) noexcept {
  return fx_graph_member_node(kind) || kind == PropertyGraphNodeKind::set_appearance;
}
// Member nodes a reusable Node Group may hold: Set Appearance and Rasterize. Their member
// belongs to the group's definition, so every placement shares one set of fills, strokes and
// settings. A Rasterize node's image leaves the group through an Image output socket.
[[nodiscard]] constexpr bool graph_group_member_node(PropertyGraphNodeKind kind) noexcept {
  return kind == PropertyGraphNodeKind::set_appearance || kind == PropertyGraphNodeKind::fx_rasterize;
}
// FX kinds an FX Graph node can hold. Frame-history filters render their graph input at
// other frames (docs/features/fx-graph.md, section 16).
[[nodiscard]] bool fx_graph_node_effect(EffectType) noexcept;
// A member of the FX Graph `container`. Masks bound to members are not members.
[[nodiscard]] inline bool fx_graph_member(const EffectEntry& effect, const Uuid& container) noexcept {
  return effect.group == container && effect.type != EffectType::mask;
}
// The FX Graph whose member `effect` is, or null.
[[nodiscard]] const EffectEntry* fx_graph_container_of(std::span<const EffectEntry> effects, const EffectEntry& effect) noexcept;
// Members that exist only as FX Graph nodes (never in a stack): Merge, Repeat End, Switch and
// Combine Channels.
[[nodiscard]] constexpr bool fx_graph_only_effect(EffectType type) noexcept {
  return type == EffectType::merge || type == EffectType::fx_repeat || type == EffectType::fx_switch ||
         type == EffectType::combine_channels;
}

// Repeat zones (docs/features/fx-graph.md, section 17). A Repeat Begin node and a Repeat End
// member node name each other through `loop_partner`. The zone holds the nodes whose image
// input reaches Begin and that reach End; they run once per pass.
// Why the zones of `graph` are malformed (nested, crossed by a wire, Iteration driving a node
// outside its zone); empty when they are well formed.
[[nodiscard]] std::string fx_graph_zone_refusal(std::span<const EffectEntry> effects, const NodeGraphTag& graph);
// The other node of a Repeat pair, or null.
[[nodiscard]] const PropertyGraphNode* fx_graph_repeat_partner(const NodeGraphTag&, const PropertyGraphNode&) noexcept;
// The ids of the nodes inside the zone that `begin` opens (Begin and End excluded).
[[nodiscard]] std::vector<Uuid> fx_graph_zone_nodes(const NodeGraphTag&, const PropertyGraphNode& begin);
// The Repeat Begin of the zone `node` is inside, or null.
[[nodiscard]] const PropertyGraphNode* fx_graph_enclosing_zone(const NodeGraphTag&, const Uuid& node);
// Whether member `effect` runs inside a Repeat zone of its FX Graph.
[[nodiscard]] bool fx_graph_member_in_zone(std::span<const EffectEntry> effects, const EffectEntry& effect);
// The Repeat Begin whose Iteration output the value node (or parameter source) `node`
// depends on through value wires, or null.
[[nodiscard]] const PropertyGraphNode* fx_graph_iteration_source(const NodeGraphTag&, const Uuid& node,
                                                                std::string_view output = {});
// Per-pass values (section 17): the writer of member `member`'s pass `pass` values, and back.
[[nodiscard]] Uuid fx_graph_pass_writer(const Uuid& member, std::uint32_t pass);
struct FxGraphPassWriter final {
  Uuid member;
  std::uint32_t pass{};
};
[[nodiscard]] std::optional<FxGraphPassWriter> fx_graph_pass_writer_of(const Uuid& writer);

// A filter's additional image input (docs/features/fx-graph.md, section 4). While its
// socket is connected, the wired image replaces the source the `property` picker chooses;
// the picker stays for scene sources (objects, images, video).
struct FxGraphSideInput final {
  std::string_view property;
  std::string_view name;
  std::string_view description;
};
// `type`'s side inputs, in port order after its primary image input (port 0).
[[nodiscard]] std::span<const FxGraphSideInput> fx_graph_side_inputs(EffectType type) noexcept;
// The index of the side input overriding `property` among `type`'s side inputs.
[[nodiscard]] std::optional<std::size_t> fx_graph_side_input(EffectType type, std::string_view property) noexcept;
// Whether the side input overriding `property` is wired, given an evaluated member's
// `fx_graph_side_inputs` bits.
[[nodiscard]] inline bool fx_graph_side_wired(std::uint32_t wired, EffectType type, std::string_view property) noexcept {
  const auto index = fx_graph_side_input(type, property);
  return index && ((wired >> *index) & 1U) != 0;
}

// Input wired straight to Output: the image passes through unchanged.
[[nodiscard]] NodeGraphTag default_fx_graph(const Uuid& container);
// The kind of the member a node stands for (unknown for Input, Output and missing members).
[[nodiscard]] EffectType fx_graph_member_type(std::span<const EffectEntry> effects, const PropertyGraphNode&) noexcept;
// Number of image inputs of an FX Graph node whose member has kind `member`: its primary
// input, then the member's side inputs, then its Mask input (Merge: Back, Front, Mask;
// Output: Result, Mask).
[[nodiscard]] std::size_t fx_graph_input_count(PropertyGraphNodeKind, EffectType member = EffectType::unknown) noexcept;
// The Mask input's port: the last input of Output, filters and Merge.
[[nodiscard]] std::optional<std::size_t> fx_graph_mask_port(PropertyGraphNodeKind,
                                                          EffectType member = EffectType::unknown) noexcept;
// The `mask.*` fields a Mask input has (mask_input_field), for listings that go by FX kind
// and so cannot tell an FX Graph node from the same FX in a stack.
[[nodiscard]] std::span<const std::string_view> fx_graph_mask_input_fields() noexcept;
// What the Mask input does (its socket's hover help).
inline constexpr std::string_view kFxGraphMaskDescription =
    "Limits where this node applies: where the wired image's coverage is zero the node passes "
    "its input through. Interpretation, Placement, Combine, Strength, Feather and Invert are "
    "on the node's Mask tab.";
[[nodiscard]] std::string_view fx_graph_input_name(PropertyGraphNodeKind, std::size_t port,
                                                   EffectType member = EffectType::unknown) noexcept;

// Value nodes an FX Graph holds (docs/features/fx-graph.md, section 15): number, integer,
// boolean, vector, color, mode and text nodes. Geometry, list, particle, loop, group, write
// and output nodes stay out.
[[nodiscard]] bool fx_graph_value_node(PropertyGraphNodeKind) noexcept;
// A filter's or Merge's parameter sockets follow its image ports: the socket at port
// kFxGraphMaxInputs + i drives the member's FX field `input_properties[i]` (the part of
// `effect.<member>.<field>` after the member id).
[[nodiscard]] std::optional<std::size_t> fx_graph_parameter_port(const PropertyGraphNode&, std::string_view field) noexcept;
// The field a member node's `port` drives; empty for image ports and other nodes.
[[nodiscard]] std::string_view fx_graph_parameter(const PropertyGraphNode&, std::size_t port) noexcept;
// Whether `field` names an FX parameter a socket can drive (a sampled FX channel).
[[nodiscard]] bool fx_graph_parameter_field(std::string_view field) noexcept;
// Connects `source` (`output` names a named output) to `node`'s socket for `field`, adding
// the socket when the node has none. Returns why it is refused; empty when done.
[[nodiscard]] std::string connect_fx_graph_parameter(NodeGraphTag&, const Uuid& node, std::string_view field,
                                                     const Uuid& source, std::string_view output);

// Connects `source`'s value output (a value node's, a control of the Input node, or a Repeat
// Begin's Iteration) to value node `node`'s input `port`. Returns why it is refused; empty when done.
[[nodiscard]] std::string connect_fx_graph_value(NodeGraphTag&, const Uuid& node, std::size_t port, const Uuid& source,
                                                 std::string_view output);

// A new value node of `kind` (fx_graph_value_node) with its default settings at `position`.
[[nodiscard]] PropertyGraphNode make_fx_graph_value_node(PropertyGraphNodeKind kind, Point position);

// Graph controls: the graph's group inputs, shown in the FX Graph's inspector controls.
// Their values are the Input node's group values and each is an output of the Input node,
// named by the control's socket id.
[[nodiscard]] const PropertyGraphNode* fx_graph_input_node(const NodeGraphTag&) noexcept;
// Adds a control of `socket`'s type, name, range and initial value. Returns its socket id;
// empty when the socket is not a value type or the graph has no Input node.
[[nodiscard]] Uuid add_fx_graph_control(NodeGraphTag&, GraphSocketDefinition socket);
// Whether the FX Graph's value part does anything: some parameter socket is connected.
[[nodiscard]] bool fx_graph_drives_parameters(const NodeGraphTag&) noexcept;
// Whether any FX Graph in the document drives parameters (its value nodes then run in the
// shared node-graph pass, once per object carrying its Style).
[[nodiscard]] bool document_drives_fx_graphs(const Document&) noexcept;
// Calls `visit(object, definition, container)` for every enabled Style tag whose definition
// holds an enabled FX Graph that drives parameters, each object and graph once.
void visit_driven_fx_graphs(const Document&,
                            const std::function<void(const Uuid& object, const StyleDefinitionIntent&, const EffectEntry&)>& visit);
// Per object, the FX parameters its FX Graphs drive, as samples on their Style definitions
// (Document::fx_graph_overrides). Built from GraphEvaluation::fx_overrides.
struct FxGraphOverrides final {
  std::unordered_map<Uuid, std::vector<AnimationSample>> objects;
};
// `definition` with the overrides of its own effects applied; nullopt when none is its.
[[nodiscard]] std::optional<StyleDefinitionIntent> fx_graph_overridden_definition(const StyleDefinitionIntent&,
                                                                                std::span<const AnimationSample>);
// The graph the shared node-graph pass evaluates for one object carrying the Style: the
// value nodes, one Group Value per control (id = the control's socket id) and, per driven
// member, a Write Property (id = the member's id) whose sockets are the member's
// `effect.<member>.<field>` on the evaluating object. Image nodes are left out.
[[nodiscard]] NodeGraphTag fx_graph_value_graph(const NodeGraphTag&);

// The graph's shape, image wiring and the membership invariant. `effects` is the Style's list.
[[nodiscard]] bool valid_fx_graph(std::span<const EffectEntry> effects, const EffectEntry& container) noexcept;
// Why a connection from `source` (`output` names the Input node's output) into `target`'s
// `port` is refused; empty when it is allowed. Cycles are refused. `effects` is the Style's list.
[[nodiscard]] std::string fx_graph_connection_refusal(std::span<const EffectEntry> effects, const NodeGraphTag&,
                                                      const Uuid& target, std::size_t port, const Uuid& source,
                                                      std::string_view output);

// Adds `member` (a new entry with default settings) and its node at `position` (editor
// space). Returns the member id; empty when its kind cannot be a node or the container is
// missing. A Repeat End (fx_repeat) comes with its Repeat Begin at `position` and itself to
// the right, reading Begin's Previous Image.
[[nodiscard]] Uuid add_fx_graph_node(std::vector<EffectEntry>& effects, const Uuid& container, EffectEntry member,
                                     Point position);
// Applies an edited graph: removes the members whose nodes were deleted (and the masks
// bound to them) and refuses nodes without a member. False leaves `effects` unchanged.
[[nodiscard]] bool apply_fx_graph(std::vector<EffectEntry>& effects, const Uuid& container, NodeGraphTag graph,
                                  std::vector<Uuid>* removed = nullptr);
// For a capture of one node (docs/features/fx-graph.md, section 13): when `member` is a node
// of an FX Graph in `effects`, the graph's Output reads that node (with `input`, what the
// node's image input reads), so only the nodes reaching it run, and the container passes
// that result through unchanged (enabled, Replace, Normal, 100 %). Returns the container's
// id; empty when `member` is not a graph node.
[[nodiscard]] Uuid retarget_fx_graph_output(std::vector<EffectEntry>& effects, const Uuid& member, bool input);
// After a copy renamed entries: the graph takes its container's id, member nodes their
// members' new ids. `renamed` maps an old id to its new one (null keeps it).
void remap_fx_graph(NodeGraphTag&, const Uuid& container, const std::function<const Uuid*(const Uuid&)>& renamed);

}  // namespace vecto::core
