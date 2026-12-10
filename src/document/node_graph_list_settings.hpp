#pragma once
#include "vecto/core/node_graph_lists.hpp"

namespace vecto::core {
// Item settings are in item-type order. A Field item leads with its layer
// settings, then its Field's settings (without the kind, which the item fixes).
inline constexpr std::size_t kGraphFieldItemLayerSettings = 5;
[[nodiscard]] bool valid_graph_list_item_settings(PropertyGraphNodeKind, const NativeGraphNodeType& item,
    std::span<const AnimationValue>);
[[nodiscard]] std::vector<bool> graph_list_item_visible(PropertyGraphNodeKind, const NativeGraphNodeType& item,
    std::span<const AnimationValue>);
// A Field item's Field settings in its Field type's order, kind included.
[[nodiscard]] std::vector<AnimationValue> graph_field_item_settings(const NativeGraphNodeType& item,
    std::span<const AnimationValue>);
// A Field item's layer over `field`.
[[nodiscard]] FieldAssignment graph_field_item_layer(const Uuid& field, std::span<const AnimationValue>);
} // namespace vecto::core
