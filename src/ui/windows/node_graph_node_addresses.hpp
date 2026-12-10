#pragma once
#include "vecto/core/animation.hpp"
#include "vecto/core/editor_services.hpp"
#include <functional>
#include <string_view>
#include <vector>

namespace vecto::ui::windows {
// Whether a node is selected with the edited one: every selected node of a compatible
// type is edited together (multi-editing).
using GraphNodeSelected = std::function<bool(const core::Uuid&)>;
// The addresses a node setting row edits: node `id` in graph `current` and, when `id` is
// selected, every other selected node with the same setting. Wired settings are skipped.
// Shared by the node cards and the Attributes view of selected nodes (MAT-010).
[[nodiscard]] std::vector<core::AnimationPropertyAddress> graph_node_card_addresses(core::EditorServices&,
    const core::NodeGraphRef& current, const GraphNodeSelected& selected, const core::Uuid& id, std::string_view field);
[[nodiscard]] std::vector<core::AnimationPropertyAddress> graph_node_value_addresses(core::EditorServices&,
    const core::NodeGraphRef& current, const GraphNodeSelected& selected, const core::Uuid& id, std::size_t port);
[[nodiscard]] std::vector<core::AnimationPropertyAddress> graph_node_parameter_addresses(core::EditorServices&,
    const core::NodeGraphRef& current, const GraphNodeSelected& selected, const core::Uuid& id, std::string_view field);
// The edit targets of a graph setting gesture: the owners of `addresses`, so an open graph
// stays editable while other objects, or none, are selected; the selection without addresses.
[[nodiscard]] std::vector<core::Uuid> graph_edit_targets(core::EditorServices&,
    const std::vector<core::AnimationPropertyAddress>& addresses);
}  // namespace vecto::ui::windows
