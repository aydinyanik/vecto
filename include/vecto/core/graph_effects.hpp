#pragma once
// FX nodes of object node graphs (docs/features/procedural-materials.md, section 4.2).
// An FX list belongs to a Style definition or to a Node Graph tag. A tag's FX belong to
// the object carrying the tag: their tracks are effect.<member>.<field> on that object,
// and an EffectSelection names the object as its `definition`. The members of the nodes
// inside a reusable Node Group belong to the group's definition instead (its id is the
// owner of their tracks), so every placement of the group shares them. A member's id is its
// node's id, unique among the object's graphs, so the object and the member id find the
// list.

#include "vecto/core/appearance.hpp"

#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace vecto::core {

class Document;

// The binding index of a graph FX's records: no Style definition position.
inline constexpr std::uint32_t kNoEffectDefinitionHint = std::numeric_limits<std::uint32_t>::max();

// The FX node members of `graph`; empty when it has none.
[[nodiscard]] std::span<const EffectEntry> graph_effects(const NodeGraphTag& graph) noexcept;

// The graph of object `owner` whose FX list holds `effect`, or null.
[[nodiscard]] const NodeGraphTag* graph_effect_tag(const Document&, const Uuid& owner, const Uuid& effect) noexcept;
[[nodiscard]] NodeGraphTag* mutable_graph_effect_tag(Document&, const Uuid& owner, const Uuid& effect);

// The FX list holding `effect` under `owner`: Style definition `owner`'s list, or the list
// of the graph of object `owner` that holds `effect`. Null when neither does.
[[nodiscard]] const std::vector<EffectEntry>* effect_list_of(const Document&, const Uuid& owner,
                                                             const Uuid& effect) noexcept;
[[nodiscard]] std::vector<EffectEntry>* mutable_effect_list_of(Document&, const Uuid& owner, const Uuid& effect);

template <class D>
[[nodiscard]] auto* effect_list_in(D& document, const Uuid& owner, const Uuid& effect) {
  if constexpr (std::is_const_v<D>) return effect_list_of(document, owner, effect);
  else return mutable_effect_list_of(document, owner, effect);
}

// Gives the fills and strokes a Rasterize or Set Appearance member holds, and their nested
// components (ramp stops, profile points, dashes), fresh ids through `renew`. Appearance entry
// ids are unique in a document and name their tracks, so every copy of a member needs this.
void renew_graph_appearance_ids(EffectEntry& member, const std::function<void(Uuid&)>& renew);

// The member kinds a reusable Node Group may hold (graph_group_member_node, fx_graph.hpp).
[[nodiscard]] constexpr bool graph_group_member_effect(EffectType type) noexcept {
  return type == EffectType::set_appearance || graph_rasterize_effect(type);
}

// Who holds the member of `node` as evaluation names it. A node of object `owner`'s own graphs
// is {owner, node}. A node inside a Node Group is evaluated under its placement path
// ("<placement>/.../<node>", expanded_graph_node): its member belongs to the innermost
// placement's definition, shared by every placement, so the result is {definition, node}.
// `placement` is the graph the node shows in: the object's graph, with the placement path
// for a node inside a group. All ids are empty when the path no longer resolves.
struct GraphMemberHolder final {
  Uuid owner;
  Uuid node;
  NodeGraphRef placement;
};
[[nodiscard]] GraphMemberHolder graph_member_holder(const Document&, const Uuid& owner, const Uuid& node);

// Whether the members held by `holder` show on `object`: the object itself, or a Node Group
// definition one of the object's graphs places (directly or through nested groups).
[[nodiscard]] bool graph_member_holder_shows_on(const Document&, const Uuid& holder, const Uuid& object);

// The Rasterize or Set Appearance member `node` of `owner`, or null: `owner` is an object (its
// graphs; `node` may then be a placement path into a Node Group) or a Node Group definition.
// Its fills and strokes are the AppearanceOwnerKind::graph_node target {holder, node} of
// graph_member_holder.
[[nodiscard]] const EffectEntry* graph_appearance_member(const Document&, const Uuid& owner, const Uuid& node) noexcept;

// The fills and strokes of member node `node` of object `owner` as a bridge names it: the
// node's id, or "<placement>/.../<node>" for a node inside a Node Group placed by one of
// `owner`'s graphs. The target names the holder (graph_member_holder). nullopt when the text
// is not such a name or no Rasterize or Set Appearance member matches.
[[nodiscard]] std::optional<AppearanceTarget> graph_appearance_target(const Document&, const Uuid& owner,
                                                                      std::string_view node);

// The appearance list holding fill or stroke `entry` of `owner`: a Style definition's
// entries, a Rasterize node's fills in `owner`'s graphs, or `owner`'s own (base) entries.
// Tracks appearance.entry.<entry>.* on `owner` resolve through it.
[[nodiscard]] AppearanceTarget appearance_target_holding(const Document&, const Uuid& owner, std::string_view entry);
// The same for an appearance.entry.<entry>.* property of `owner` (base list for others).
[[nodiscard]] inline AppearanceTarget appearance_property_target(const Document& document, const Uuid& owner,
                                                                 std::string_view property) {
  constexpr std::string_view prefix = "appearance.entry.";
  constexpr std::size_t id_length = 36;
  return appearance_target_holding(document, owner,
      property.starts_with(prefix) ? property.substr(prefix.size(), id_length) : std::string_view{});
}
// Every appearance list of `owner`: a Style definition's, or the object's own and its
// Rasterize nodes' fills.
[[nodiscard]] std::vector<AppearanceTarget> owner_appearance_targets(const Document&, const Uuid& owner);

// Whether `owner` is an object carrying graph FX (not a Style definition).
[[nodiscard]] bool graph_effect_owner(const Document&, const Uuid& owner) noexcept;

// Image nodes in an object graph: FX, Object Image and Merge nodes (`fx_stage`, `fx_merge`,
// one member each), Rasterize (`fx_rasterize`, a member whose one input is geometry) and Image
// Output (`fx_output`). Repeat Begin, Switch and FX Baker work as in FX Graphs.
[[nodiscard]] bool graph_image_node(PropertyGraphNodeKind) noexcept;

// Why `graph` (an object's graph) breaks the image rules: an FX node without its member or
// a member without its node, two Image Outputs with one name, an image wired into a geometry or
// value input (data flows from geometry and values to images, never back), something other
// than an image wired into an image input, anything but a value driving an FX parameter or
// a Field in a Field socket, or a malformed Repeat zone. Empty when it keeps them.
// `document` supplies the Node Group definitions: a placement's Image output (a Rasterize node
// inside the group) is an image source. Without it, wires from group placements are not judged.
// `graph` may be a Node Group definition: an image leaves it only through an Image output socket.
[[nodiscard]] std::string graph_image_refusal(const NodeGraphTag& graph, const Document* document = nullptr);

// Image chains of an object graph (owner, 2026-11-14). A chain head (Rasterize, Object
// Image, Merge or Switch) owns the FX that follow it in single file: each next FX node is
// the only consumer of the node before it and takes it on its image input. A chain stops
// at a branch, a mask input, another head, a Repeat or FX Baker, or the Image Output.
[[nodiscard]] bool graph_image_chain_head(const NodeGraphTag& graph, const PropertyGraphNode& node) noexcept;
// The FX nodes of `head`'s chain, in processing order.
[[nodiscard]] std::vector<Uuid> graph_image_chain(const NodeGraphTag& graph, const Uuid& head);
// The head whose chain holds `node` (a head holds itself); empty when none does.
[[nodiscard]] Uuid graph_image_chain_owner(const NodeGraphTag& graph, const Uuid& node);

// Drops the FX members whose node is gone and returns their ids.
std::vector<Uuid> prune_graph_effects(NodeGraphTag& graph);

// Field sockets of FX nodes (procedural-materials.md, MAT-012; Primitive nodes in
// graph_node_fields.hpp share these functions). An FX node's Field socket
// for parameter `field` is the input whose input_properties entry is "field:<field>"; its
// port follows the image inputs like a value parameter port. The member's Fields list
// holds one source layer per wired Field source (field_id = the source node's id), whose
// targets are the parameters it is wired into.
inline constexpr std::string_view kGraphFieldSocketPrefix = "field:";
[[nodiscard]] inline std::string graph_field_socket(std::string_view field) {
  return std::string(kGraphFieldSocketPrefix) + std::string(field);
}
// The parameter of Field socket entry `input_property`; empty for any other input.
[[nodiscard]] inline std::string_view graph_field_socket_parameter(std::string_view input_property) noexcept {
  return input_property.starts_with(kGraphFieldSocketPrefix) ? input_property.substr(kGraphFieldSocketPrefix.size())
                                                             : std::string_view{};
}
// The parameter whose Field socket is `node`'s input `port`; empty when it is none.
[[nodiscard]] std::string_view graph_fx_field_socket(const PropertyGraphNode& node, std::size_t port) noexcept;
// The port of `node`'s Field socket for `field`, when it has one.
[[nodiscard]] std::optional<std::size_t> graph_fx_field_port(const PropertyGraphNode& node, std::string_view field) noexcept;
// Gives each FX member the source layers of its wired Field sockets: a wired source
// without a layer gets one with the defaults of a new Style Field layer, a layer's
// targets become the sockets its source is wired into, and a source layer whose source
// is no longer wired is removed. Other layers (groups and modifiers) are kept. Field
// sockets nothing is wired into are removed with their ports.
void sync_graph_field_layers(NodeGraphTag& graph);
// Every Field socket of FX node `node` in `graph`, one per Field-aware parameter of its FX in
// that FX's target order: an existing socket at its port; one not yet added at the port it
// would take after the existing inputs (a connection there adds it).
struct GraphFxFieldSocket final {
  std::string field, label;
  std::size_t port{};
  bool exists{};
};
[[nodiscard]] std::vector<GraphFxFieldSocket> graph_fx_field_sockets(const NodeGraphTag& graph, const PropertyGraphNode& node);
// A Primitive, Bend or deformer Modifier node's Field sockets (graph_node_fields.hpp), one per
// target of graph_node_field_targets in inspector order; graph_fx_field_sockets returns these
// for such a node.
[[nodiscard]] std::vector<GraphFxFieldSocket> graph_node_field_sockets(const PropertyGraphNode& node);
// The object whose graphs hold FX member `member`, when one does (Field layer owners name
// an FX by its id alone).
[[nodiscard]] std::optional<Uuid> graph_effect_object(const Document&, const Uuid& member);
// Whether `layers` may be FX member `member`'s Field list in `graph`: every source layer
// names a node wired into one of the member's Field sockets.
[[nodiscard]] bool graph_field_layers_valid(const NodeGraphTag& graph, const Uuid& member,
                                            const std::vector<FieldAssignment>& layers);
// Wires output `output` of `source` into FX node `node`'s Field socket for `field`, adding
// the socket when it is new. Returns why it cannot, or empty. sync_graph_field_layers (run
// by every graph replacement) then gives the member its layer.
[[nodiscard]] std::string connect_graph_fx_field(NodeGraphTag& graph, const Uuid& node, std::string_view field,
                                                 const Uuid& source, std::string_view output);
// The Attributes Field icon on an FX node parameter (MAT-012): adds a Field node of `kind`
// (a graph-local constructor) or an Object Properties node reading scene Field `scene_field`
// left of the FX node, wired into its Field socket for `field`. Returns the new node's id,
// or empty with `refusal` set.
[[nodiscard]] Uuid add_graph_fx_field_node(NodeGraphTag& graph, const Uuid& member, std::string_view field,
                                           FieldKind kind, std::string& refusal);
[[nodiscard]] Uuid add_graph_fx_field_reader(NodeGraphTag& graph, const Uuid& member, std::string_view field,
                                             const Uuid& scene_field, std::string name, std::string& refusal);
// GraphEvaluation::fx_fields key of `member`'s Field socket for `field` on `owner`.
[[nodiscard]] inline std::string graph_fx_field_key(const Uuid& owner, const Uuid& member, std::string_view field) {
  return owner.text() + ':' + member.text() + ':' + std::string(field);
}

// After a copy renamed `graph`'s nodes (old id text -> new id): each member takes its
// node's new id and `group` = the graph's id.
void remap_graph_effects(NodeGraphTag& graph, const std::unordered_map<std::string, Uuid>& renamed);

// Adds the FX members of pasted or duplicated `fragment` (already renamed) to `graph`.
void merge_graph_effects(NodeGraphTag& graph, const NodeGraphTag& fragment);

// Adds `member` (a new entry) and its FX or Merge node at `position` to an object graph.
// Returns the node id (= the member id); empty when its kind cannot be a node.
[[nodiscard]] Uuid add_graph_fx_node(NodeGraphTag& graph, EffectEntry member, Point position);

}  // namespace vecto::core
