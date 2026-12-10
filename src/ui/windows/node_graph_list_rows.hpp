#pragma once
#include "node_graph_noise_rows.hpp"
#include "vecto/core/node_graph_lists.hpp"

namespace vecto::ui::windows {
// Widget-free presentation of Field List and Effector List cards: one fold group
// per item ("@group:item:<id>"), the Effector item Field socket ("@linked:<id>"),
// the item settings, and a trailing add row. Folding is view state only.
inline constexpr std::string_view kNodeGraphListItemGroup = "@group:item:";
inline constexpr std::string_view kNodeGraphListAdd = "@group:+";
std::vector<NodeGraphNoiseRow> node_graph_list_rows(const core::PropertyGraphNode& node, const NodeGraphPropertyView& view);
// The item owning a header row id, or empty for other rows.
std::optional<core::Uuid> node_graph_list_header_item(std::string_view row);
}  // namespace vecto::ui::windows
