#pragma once
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
// Field List and Effector List nodes. Each item has a stable id and a native
// Field or Effector kind ("field.<kind>", "effector.<kind>"). The node's
// native_type records the items in order ("field_list;<id>=<type>;..."), and
// every item setting is a native value named "item.<id>.<setting>", so
// persistence, undo, linking and animation follow the item, not its position.
// Effector List items also own a leading Field socket "item.<id>.field".
inline constexpr std::string_view kGraphFieldListType = "field_list";
inline constexpr std::string_view kGraphEffectorListType = "effector_list";
inline constexpr std::string_view kGraphListItemPrefix = "item.";
inline constexpr std::string_view kGraphListItemField = "field";
// Field List layer settings, shared with the hierarchy Fields tab.
inline constexpr std::string_view kGraphLayerEnabled = "layer.enabled";
inline constexpr std::string_view kGraphLayerBlend = "layer.blend";
inline constexpr std::string_view kGraphLayerStrength = "layer.strength";
inline constexpr std::string_view kGraphLayerCloneSpace = "layer.clone_space";
inline constexpr std::string_view kGraphLayerPoints = "layer.point_sampling";

struct GraphListItem final {
  Uuid id;
  std::string type;
};
[[nodiscard]] constexpr bool graph_is_list(PropertyGraphNodeKind kind) noexcept {
  return kind == PropertyGraphNodeKind::field_list || kind == PropertyGraphNodeKind::effector_list;
}
[[nodiscard]] std::vector<GraphListItem> graph_list_items(const PropertyGraphNode&);
// Kinds an item may take, as types whose properties are the item's settings.
[[nodiscard]] std::span<const NativeGraphNodeType> graph_list_item_types(PropertyGraphNodeKind);
[[nodiscard]] const NativeGraphNodeType* graph_list_item_type(PropertyGraphNodeKind, std::string_view type);
// The node's full settings schema ("item.<id>.<setting>" in item order).
[[nodiscard]] std::shared_ptr<const NativeGraphNodeType> graph_list_type(const PropertyGraphNode&);
[[nodiscard]] bool configure_graph_list(PropertyGraphNode&, PropertyGraphNodeKind);
[[nodiscard]] bool add_graph_list_item(PropertyGraphNode&, std::string_view type, const Uuid& item);
[[nodiscard]] bool remove_graph_list_item(PropertyGraphNode&, const Uuid& item);
// Moves an item to `index` in the item order; its settings, values and wires move with it.
[[nodiscard]] bool move_graph_list_item(PropertyGraphNode&, const Uuid& item, std::size_t index);
[[nodiscard]] bool valid_graph_list(const PropertyGraphNode&);
[[nodiscard]] bool valid_graph_list_value(const PropertyGraphNode&, std::string_view, const AnimationValue&);
[[nodiscard]] std::vector<bool> graph_list_visible_properties(const PropertyGraphNode&);
[[nodiscard]] std::string graph_list_item_setting(const Uuid& item, std::string_view setting);
// Splits "item.<id>.<setting>"; empty when the name is not an item setting.
[[nodiscard]] std::optional<std::pair<Uuid, std::string_view>> graph_list_item_setting_parts(std::string_view);
// Item setting names that animation addresses ("graph.*.*.item.*.$") bind by position.
[[nodiscard]] std::optional<std::uint32_t> graph_list_setting_name_index(std::string_view) noexcept;
[[nodiscard]] std::string_view graph_list_setting_name(std::uint32_t) noexcept;
// Settings holding an object reference (picked; animated as Step optional references).
[[nodiscard]] bool graph_list_reference_setting(std::string_view setting) noexcept;

// Builds the list's native Fields as layers of one Field stack, or its native
// Effectors with their Field inputs, in the evaluation's construction workspace.
[[nodiscard]] GraphFieldPtr evaluate_graph_field_list(std::shared_ptr<Document>& workspace, const Document&,
    const Uuid& owner, const PropertyGraphNode&, std::span<const GraphValue>, std::string& error);
[[nodiscard]] GraphEffectorPtr evaluate_graph_effector_list(std::shared_ptr<Document>& workspace, const Document&,
    const Uuid& owner, const PropertyGraphNode&, std::span<const GraphValue>, std::string& error);
} // namespace vecto::core
