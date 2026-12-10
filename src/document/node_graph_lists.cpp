#include "node_graph_list_settings.hpp"
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
constexpr std::size_t kMaximumItems = 64;

std::string_view list_type(PropertyGraphNodeKind kind) {
  return kind == K::field_list ? kGraphFieldListType : kind == K::effector_list ? kGraphEffectorListType : std::string_view{};
}
std::optional<std::vector<GraphListItem>> parse(PropertyGraphNodeKind kind, std::string_view text) {
  const auto prefix = list_type(kind);
  if (prefix.empty() || !text.starts_with(prefix)) return {};
  text.remove_prefix(prefix.size());
  std::vector<GraphListItem> items;
  while (!text.empty()) {
    if (text.front() != ';') return {};
    text.remove_prefix(1);
    const auto end = std::min(text.find(';'), text.size());
    const auto entry = text.substr(0, end);
    text.remove_prefix(end);
    const auto equals = entry.find('=');
    if (equals == std::string_view::npos || !is_uuid_v7(entry.substr(0, equals))) return {};
    GraphListItem item{Uuid{std::string(entry.substr(0, equals))}, std::string(entry.substr(equals + 1))};
    if (!graph_list_item_type(kind, item.type) ||
        std::ranges::any_of(items, [&](const auto& other) { return other.id == item.id; })) return {};
    items.push_back(std::move(item));
  }
  if (items.size() > kMaximumItems) return {};
  return items;
}
std::string format(PropertyGraphNodeKind kind, std::span<const GraphListItem> items) {
  std::string text(list_type(kind));
  for (const auto& item : items) text += ';' + item.id.text() + '=' + item.type;
  return text;
}
std::string socket(const Uuid& item) { return graph_list_item_setting(item, kGraphListItemField); }
// Ports in order: Effector List Field sockets, then every item's settings.
std::vector<std::string> ports(PropertyGraphNodeKind kind, std::span<const GraphListItem> items) {
  std::vector<std::string> result;
  if (kind == K::effector_list) for (const auto& item : items) result.push_back(socket(item.id));
  for (const auto& item : items)
    for (const auto& spec : graph_list_item_type(kind, item.type)->properties)
      result.push_back(graph_list_item_setting(item.id, spec.id));
  return result;
}
std::size_t sockets(PropertyGraphNodeKind kind, std::size_t items) { return kind == K::effector_list ? items : 0; }
// Rebuilds the node for `items`; ports that persist keep their values and wires.
void rebuild(PropertyGraphNode& node, std::span<const GraphListItem> items) {
  const auto old = node;
  node.native_type = format(node.kind, items);
  node.input_properties = ports(node.kind, items);
  node.inputs.assign(std::max(std::size_t{5}, node.input_properties.size()), {});
  node.input_outputs.assign(node.input_properties.size(), {});
  node.native_values.clear();
  const auto first = sockets(node.kind, items.size()), old_first = sockets(old.kind, graph_list_items(old).size());
  for (std::size_t port = 0; port < node.input_properties.size(); ++port) {
    const auto at = graph_property_port(old, node.input_properties[port]);
    const bool kept = at < old.input_properties.size();
    if (kept && at < old.inputs.size()) node.inputs[port] = old.inputs[at];
    if (kept && at < old.input_outputs.size()) node.input_outputs[port] = old.input_outputs[at];
    if (port < first) continue;
    if (kept && at >= old_first && at - old_first < old.native_values.size()) {
      node.native_values.push_back(old.native_values[at - old_first]);
      continue;
    }
    const auto parts = graph_list_item_setting_parts(node.input_properties[port]);
    const auto item = std::ranges::find(items, parts->first, &GraphListItem::id);
    const auto& properties = graph_list_item_type(node.kind, item->type)->properties;
    node.native_values.push_back(std::ranges::find(properties, parts->second, &NativeGraphProperty::id)->initial);
  }
  while (!node.input_outputs.empty() && node.input_outputs.back().empty()) node.input_outputs.pop_back();
}
}

std::vector<GraphListItem> graph_list_items(const PropertyGraphNode& node) {
  return parse(node.kind, node.native_type).value_or(std::vector<GraphListItem>{});
}
std::string graph_list_item_setting(const Uuid& item, std::string_view setting) {
  return std::string(kGraphListItemPrefix) + item.text() + '.' + std::string(setting);
}
std::optional<std::pair<Uuid, std::string_view>> graph_list_item_setting_parts(std::string_view name) {
  if (!name.starts_with(kGraphListItemPrefix)) return {};
  name.remove_prefix(kGraphListItemPrefix.size());
  const auto dot = name.find('.');
  if (dot == std::string_view::npos || !is_uuid_v7(name.substr(0, dot))) return {};
  return std::pair{Uuid{std::string(name.substr(0, dot))}, name.substr(dot + 1)};
}
std::shared_ptr<const NativeGraphNodeType> graph_list_type(const PropertyGraphNode& node) {
  const auto items = parse(node.kind, node.native_type);
  if (!items) return nullptr;
  static std::mutex mutex;
  constexpr std::size_t maximum_cached_types = 64;
  static std::map<std::string, std::shared_ptr<const NativeGraphNodeType>, std::less<>> types;
  const std::scoped_lock lock(mutex);
  if (const auto at = types.find(node.native_type); at != types.end()) return at->second;
  auto type = std::make_shared<NativeGraphNodeType>();
  type->id = node.native_type;
  type->label = node.kind == K::field_list ? "Field List" : "Effector List";
  for (const auto& item : *items)
    for (auto spec : graph_list_item_type(node.kind, item.type)->properties) {
      spec.id = graph_list_item_setting(item.id, spec.id);
      type->properties.push_back(std::move(spec));
    }
  // Active callers retain their handles; eviction only releases the cache's
  // ownership. Per-schema size is bounded by the existing 64-item limit.
  if (types.size() >= maximum_cached_types) types.erase(types.begin());
  return types.emplace(node.native_type, std::move(type)).first->second;
}
bool configure_graph_list(PropertyGraphNode& node, PropertyGraphNodeKind kind) {
  if (!graph_is_list(kind)) return false;
  node.kind = kind;
  node.native_type = std::string(list_type(kind));
  node.native_values.clear(); node.input_properties.clear(); node.input_outputs.clear();
  node.inputs.assign(5, {});
  for (auto& profile : node.trim_profiles) profile.clear();
  node.shape_profile.clear();
  return true;
}
bool add_graph_list_item(PropertyGraphNode& node, std::string_view type, const Uuid& item) {
  auto items = parse(node.kind, node.native_type);
  if (!items || items->size() >= kMaximumItems || !graph_list_item_type(node.kind, type) || !is_uuid_v7(item.text()) ||
      std::ranges::find(*items, item, &GraphListItem::id) != items->end()) return false;
  items->push_back({item, std::string(type)});
  rebuild(node, *items);
  return true;
}
bool remove_graph_list_item(PropertyGraphNode& node, const Uuid& item) {
  auto items = parse(node.kind, node.native_type);
  if (!items) return false;
  const auto at = std::ranges::find(*items, item, &GraphListItem::id);
  if (at == items->end()) return false;
  items->erase(at);
  rebuild(node, *items);
  return true;
}
bool move_graph_list_item(PropertyGraphNode& node, const Uuid& item, std::size_t index) {
  auto items = parse(node.kind, node.native_type);
  if (!items) return false;
  const auto at = std::ranges::find(*items, item, &GraphListItem::id);
  if (at == items->end() || index >= items->size()) return false;
  const auto from = std::size_t(at - items->begin());
  if (from == index) return false;
  auto moved = std::move(*at);
  items->erase(at);
  items->insert(items->begin() + std::ptrdiff_t(index), std::move(moved));
  rebuild(node, *items);
  return true;
}
bool valid_graph_list(const PropertyGraphNode& node) {
  const auto items = parse(node.kind, node.native_type);
  if (!items || node.input_properties != ports(node.kind, *items) || node.inputs.size() < node.input_properties.size())
    return false;
  const auto first = sockets(node.kind, items->size());
  std::size_t offset = 0;
  for (const auto& item : *items) {
    const auto& type = *graph_list_item_type(node.kind, item.type);
    if (offset + type.properties.size() > node.native_values.size()) return false;
    if (!valid_graph_list_item_settings(node.kind, type,
            std::span(node.native_values).subspan(offset, type.properties.size()))) return false;
    offset += type.properties.size();
  }
  return offset == node.native_values.size() && node.input_properties.size() == first + offset;
}
bool valid_graph_list_value(const PropertyGraphNode& node, std::string_view name, const AnimationValue& value) {
  const auto at = graph_native_property_index(node, name);
  if (at >= node.native_values.size()) return false;
  auto next = node;
  next.native_values[at] = value;
  return valid_graph_list(next);
}
std::vector<bool> graph_list_visible_properties(const PropertyGraphNode& node) {
  std::vector<bool> result;
  std::size_t offset = 0;
  for (const auto& item : graph_list_items(node)) {
    const auto& type = *graph_list_item_type(node.kind, item.type);
    if (offset + type.properties.size() > node.native_values.size()) break;
    auto visible = graph_list_item_visible(node.kind, type, std::span(node.native_values).subspan(offset, type.properties.size()));
    visible.resize(type.properties.size(), true);
    result.insert(result.end(), visible.begin(), visible.end());
    offset += type.properties.size();
  }
  result.resize(node.native_values.size(), true);
  return result;
}
} // namespace vecto::core
