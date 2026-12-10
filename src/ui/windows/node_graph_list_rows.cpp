#include "node_graph_list_rows.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
std::vector<NodeGraphNoiseRow> node_graph_list_rows(const core::PropertyGraphNode& node, const NodeGraphPropertyView& view) {
  std::vector<NodeGraphNoiseRow> rows;
  const auto type = core::graph_native_type(node);
  if (!core::graph_is_list(node.kind) || !type) return rows;
  const auto visible = core::graph_native_visible_properties(node);
  const auto inputs = core::graph_native_input_count(node);
  const auto items = core::graph_list_items(node);
  for (std::size_t index = 0; index < items.size(); ++index) {
    const auto& item = items[index];
    const auto* item_type = core::graph_list_item_type(node.kind, item.type);
    const auto path = "item:" + item.id.text();
    NodeGraphNoiseRow header{NodeGraphNoiseRow::Kind::group,
        {std::string(kNodeGraphNoiseGroupPrefix) + path, item_type ? item_type->label : item.type, std::string{}}};
    header.expanded = node_graph_noise_group_expanded(view, path);
    const bool open = header.expanded;
    rows.push_back(std::move(header));
    if (node.kind == core::PropertyGraphNodeKind::effector_list && index < inputs) {
      NodeGraphNoiseRow socket{NodeGraphNoiseRow::Kind::linked,
          {std::string(kNodeGraphNoiseLinkedPrefix) + item.id.text(), "Field", std::string{}}};
      socket.port = index; socket.group = path; socket.depth = 1;
      rows.push_back(std::move(socket));
    }
    for (std::size_t setting = 0; setting < type->properties.size(); ++setting) {
      const auto& spec = type->properties[setting];
      const auto parts = core::graph_list_item_setting_parts(spec.id);
      if (!parts || parts->first != item.id) continue;
      NodeGraphNoiseRow row{NodeGraphNoiseRow::Kind::field, spec};
      row.port = inputs + setting; row.group = path; row.depth = 1;
      row.shown = open && setting < visible.size() && visible[setting];
      rows.push_back(std::move(row));
    }
  }
  rows.push_back({NodeGraphNoiseRow::Kind::group, {std::string(kNodeGraphListAdd),
      node.kind == core::PropertyGraphNodeKind::field_list ? "Add Field…" : "Add Effector…", std::string{}}});
  return rows;
}
std::optional<core::Uuid> node_graph_list_header_item(std::string_view row) {
  if (!row.starts_with(kNodeGraphListItemGroup)) return {};
  const auto text = row.substr(kNodeGraphListItemGroup.size());
  if (!core::is_uuid_v7(text)) return {};
  return core::Uuid{std::string(text)};
}
}  // namespace vecto::ui::windows
