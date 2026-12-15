// Link to Data Source (docs/features/data-sources.md 8.1-8.4).
#include "vecto/core/data_link.hpp"

#include "vecto/core/data_cell_conversion.hpp"
#include "vecto/core/data_table.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/node_graph_data.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_modeling.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;

PropertyGraphNode make_node(K kind, Point position) {
  PropertyGraphNode node;
  node.id = make_uuid_v7();
  node.kind = kind;
  node.position = position;
  node.input_values = graph_input_defaults(kind);
  node.inputs.resize(std::max(node.inputs.size(), graph_node_type(kind)->input_count));
  if (graph_is_modeling(kind)) configure_graph_modeling(node);
  node.input_outputs.resize(node.inputs.size());
  return node;
}

// An existing node with this identity and kind (its settings and keys stay), else a new one.
PropertyGraphNode keep_node(const NodeGraphTag& tag, const Uuid& id, K kind, Point at) {
  if (const auto* old = id.empty() ? nullptr : graph_node(tag, id); old && old->kind == kind) return *old;
  auto node = make_node(kind, at);
  if (!id.empty()) node.id = id;
  return node;
}

void connect(PropertyGraphNode& to, std::size_t port, const PropertyGraphNode& from, std::string socket = {}) {
  if (to.inputs.size() <= port) to.inputs.resize(port + 1);
  to.input_outputs.resize(to.inputs.size());
  to.inputs[port] = from.id;
  to.input_outputs[port] = std::move(socket);
}

void disconnect_all(PropertyGraphNode& node) {
  std::ranges::fill(node.inputs, std::nullopt);
  node.input_outputs.assign(node.inputs.size(), {});
}

// The Vec2D socket that holds `property` as its X or Y component.
struct Component final {
  std::string socket;
  bool second{};
};
std::optional<Component> vector_component(std::span<const GraphWriteProperty> specs, std::string_view property) {
  for (const auto& spec : specs) {
    if (spec.second.empty() || spec.resource != GraphResourceType{}) continue;
    if (graph_property_first(spec) == property) return Component{spec.id, false};
    if (spec.second == property) return Component{spec.id, true};
  }
  return std::nullopt;
}

std::vector<GraphChoice> definition_choices(std::string_view property) {
  std::vector<GraphChoice> choices;
  const auto* definition = find_property_definition(property);
  if (!definition) return choices;
  for (const auto& option : definition->options) choices.push_back({option.value, option.label, option.index});
  if (!choices.empty() || definition->choices.empty()) return choices;
  std::string_view rest = definition->choices;
  for (std::int64_t index = 0; !rest.empty(); ++index) {
    const auto bar = rest.find('|');
    const auto label = rest.substr(0, bar);
    choices.push_back({std::string(label), std::string(label), index});
    rest = bar == std::string_view::npos ? std::string_view{} : rest.substr(bar + 1);
  }
  return choices;
}

std::string socket_key(std::string_view socket) { return "socket." + std::string(socket); }

const PropertyGraphNode* find_kind(const NodeGraphTag& tag, K kind) {
  const PropertyGraphNode* found = nullptr;
  for (const auto& node : tag.nodes) {
    if (node.kind != kind) continue;
    if (found) return nullptr;  // Hand-built: more than one.
    found = &node;
  }
  return found;
}

std::optional<double> number_value(const PropertyGraphNode& node, std::string_view socket) {
  const auto value = graph_socket_value(node, Uuid{std::string(socket)}, GraphSocketAxis::none);
  const auto* number = value ? std::get_if<double>(&*value) : nullptr;
  return number ? std::optional{*number} : std::nullopt;
}

void set_value(PropertyGraphNode& node, std::string_view socket, AnimationValue value) {
  (void)apply_graph_socket_value(node, Uuid{std::string(socket)}, GraphSocketAxis::none, value);
}

// The column's number range, for a Remap Curve Map's identity range.
std::pair<double, double> column_range(const DataTable* table, const DataLinkSettings& settings, DataDecimal decimal) {
  double low = std::numeric_limits<double>::infinity();
  double high = -low;
  if (table && settings.row_by != DataRowMode::path) {
    if (const auto column = resolve_data_column(*table, settings.column).column) {
      for (std::size_t row = 0; row < table->row_count(); ++row) {
        if (const auto number = parse_data_number(table->cell(row, *column), decimal)) {
          low = std::min(low, *number);
          high = std::max(high, *number);
        }
      }
    }
  }
  if (!(low < high)) return {0.0, 1.0};
  return {low, high};
}

}  // namespace

std::string_view data_link_target_kind_name(DataLinkTargetKind kind) noexcept {
  switch (kind) {
    case DataLinkTargetKind::number: return "number";
    case DataLinkTargetKind::integer: return "integer";
    case DataLinkTargetKind::boolean: return "boolean";
    case DataLinkTargetKind::choice: return "choice";
    case DataLinkTargetKind::color: return "color";
    case DataLinkTargetKind::text: return "text";
    case DataLinkTargetKind::file: return "file";
  }
  return "number";
}

std::optional<DataLinkTarget> data_link_target(const Document& doc, const Uuid& owner, std::string_view property) {
  auto spec = property_link_target(doc, owner, property);
  if (!spec || property_link_vector(*spec) || spec->resource != GraphResourceType{}) return std::nullopt;
  DataLinkTarget target;
  target.property = *spec;
  auto choices = spec->id == kGraphTextContent ? std::vector<GraphChoice>{} : definition_choices(spec->id);
  switch (spec->type) {
    case AnimationValueType::number: target.kind = DataLinkTargetKind::number; break;
    case AnimationValueType::integer:
      target.kind = choices.empty() ? DataLinkTargetKind::integer : DataLinkTargetKind::choice;
      target.choice_index = true;
      break;
    case AnimationValueType::boolean: target.kind = DataLinkTargetKind::boolean; break;
    case AnimationValueType::color: target.kind = DataLinkTargetKind::color; break;
    case AnimationValueType::text: target.kind = choices.empty() ? DataLinkTargetKind::text : DataLinkTargetKind::choice; break;
    case AnimationValueType::reference:
    case AnimationValueType::optional_reference: return std::nullopt;
  }
  if (target.kind == DataLinkTargetKind::choice) target.choices = std::move(choices);
  if (spec->id == kImageSource) target.kind = DataLinkTargetKind::file;
  return target;
}

bool data_link_tag(const NodeGraphTag& tag) noexcept {
  return tag.preset == kPropertyLinkPreset &&
         std::ranges::any_of(tag.nodes, [](const PropertyGraphNode& node) { return node.kind == K::data_table; });
}

std::optional<NodeGraphTag> make_data_link(const Document& doc, const Uuid& owner, std::string_view property,
                                           const DataLinkSettings& settings, const DataTable* table) {
  const auto target = data_link_target(doc, owner, property);
  if (!target) return std::nullopt;
  NodeGraphTag tag;
  tag.id = make_uuid_v7();
  tag.preset = std::string(kPropertyLinkPreset);
  tag.name = "Data Link · " + target->property.label;
  PropertyLink link;
  link.target = target->property.id;
  link.data = true;
  link.read = make_uuid_v7();
  link.write = make_uuid_v7();
  if (target->kind == DataLinkTargetKind::choice) link.choice = make_uuid_v7();
  const bool numeric = target->kind == DataLinkTargetKind::number || target->kind == DataLinkTargetKind::integer;
  if (settings.remap && numeric) link.curve = make_uuid_v7();
  if (!build_data_link(doc, owner, link, tag) || !set_data_link_settings(tag, link, settings)) return std::nullopt;
  if (!link.curve.empty()) {
    const auto* source = doc.data.find(settings.source);
    const auto range = column_range(table, settings, source ? source->decimal : DataDecimal::point);
    for (auto& node : tag.nodes) {
      if (node.id != link.curve) continue;
      node.input_values[1] = range.first;
      node.input_values[2] = range.second;
      node.input_values[3] = range.first;
      node.input_values[4] = range.second;
    }
  }
  const auto& cell_name = settings.row_by == DataRowMode::path ? settings.path : settings.column.title;
  if (const auto* source = doc.data.find(settings.source); source && !cell_name.empty())
    tag.name = "Data Link · " + source->name + " " + cell_name + " → " + target->property.label;
  return tag;
}

bool build_data_link(const Document& doc, const Uuid& owner, const PropertyLink& link, NodeGraphTag& tag) {
  const auto target = data_link_target(doc, owner, link.target);
  if (!target || !link.data) return false;
  const bool numeric = target->kind == DataLinkTargetKind::number || target->kind == DataLinkTargetKind::integer;
  std::vector<PropertyGraphNode> nodes;
  // The Data Table keeps its identity, structural settings and socket keys.
  auto table = keep_node(tag, link.read, K::data_table, {0, 0});
  disconnect_all(table);
  // The incoming value: the writer below this tag in the stack, or the property's animation.
  auto own = make_node(K::read_animated, {0, 420});
  own.scope = graph_property_scope(target->property.id);
  configure_graph_properties(doc, owner, own);
  nodes.push_back(own);
  // The incoming value as the target's own type (a Vec2D component through Vector X/Y).
  PropertyGraphNode incoming = own;
  std::string incoming_socket = target->property.id;
  if (const auto component = vector_component(graph_properties(doc, owner), target->property.id)) {
    auto extract = make_node(component->second ? K::vector_y : K::vector_x, {200, 420});
    connect(extract, 0, own, component->socket);
    nodes.push_back(extract);
    incoming = extract;
    incoming_socket.clear();
  }
  if (target->kind == DataLinkTargetKind::number) connect(table, kDataTableEmptyNumberPort, incoming, incoming_socket);
  if (target->kind == DataLinkTargetKind::text) connect(table, kDataTableEmptyTextPort, incoming, incoming_socket);
  nodes.push_back(table);
  PropertyGraphNode source = table;
  std::string socket;
  switch (target->kind) {
    case DataLinkTargetKind::number:
    case DataLinkTargetKind::integer: socket = std::string(kDataTableNumber); break;
    case DataLinkTargetKind::boolean: socket = std::string(kDataTableSwitch); break;
    case DataLinkTargetKind::color: socket = std::string(kDataTableColor); break;
    case DataLinkTargetKind::text: socket = std::string(kDataTableText); break;
    case DataLinkTargetKind::file: socket = std::string(kDataTableFile); break;
    case DataLinkTargetKind::choice: {
      auto choice = keep_node(tag, link.choice.empty() ? make_uuid_v7() : link.choice, K::text_to_choice, {300, 0});
      disconnect_all(choice);
      choice.choices = target->choices;
      connect(choice, kTextToChoiceTextPort, table, std::string(kDataTableText));
      // A text that matches no choice keeps the incoming value (6: "Keeps the authored value").
      connect(choice, target->choice_index ? kTextToChoiceFallbackPort : kTextToChoiceFallbackNamePort, incoming,
              incoming_socket);
      nodes.push_back(choice);
      source = choice;
      socket = std::string(target->choice_index ? kTextToChoiceIndex : kTextToChoiceName);
      break;
    }
  }
  if (numeric && !link.curve.empty()) {
    auto curve = keep_node(tag, link.curve, K::curve_map, {300, 0});
    if (curve.shape_profile.empty()) curve.shape_profile = default_curve_map_profile();
    disconnect_all(curve);
    connect(curve, 0, source, socket);
    nodes.push_back(curve);
    source = curve;
    socket.clear();
  }
  auto write = keep_node(tag, link.write, K::write_property, {600, 0});
  write.reference = {};
  write.scope = graph_property_scope(target->property.id);
  disconnect_all(write);
  configure_graph_properties(doc, owner, write);
  auto port = graph_property_port(write, target->property.id);
  if (port == write.input_properties.size()) write.input_properties.push_back(target->property.id);
  write.inputs.resize(std::max(write.inputs.size(), write.input_properties.size()));
  write.input_outputs.resize(write.inputs.size());
  connect(write, port, source, socket);
  nodes.push_back(write);
  tag.nodes = std::move(nodes);
  tag.preset = std::string(kPropertyLinkPreset);
  return true;
}

std::optional<PropertyLink> parse_data_link(const Document& doc, const Uuid& owner, const NodeGraphTag& tag) {
  if (!data_link_tag(tag)) return std::nullopt;
  const auto* table = find_kind(tag, K::data_table);
  const auto* write = find_kind(tag, K::write_property);
  if (!table || !write) return std::nullopt;
  PropertyLink link;
  link.data = true;
  link.read = table->id;
  link.write = write->id;
  for (std::size_t port = 0; port < write->inputs.size() && port < write->input_properties.size(); ++port)
    if (write->inputs[port]) {
      if (!link.target.empty()) return std::nullopt;
      link.target = write->input_properties[port];
    }
  if (link.target.empty()) return std::nullopt;
  if (const auto* choice = find_kind(tag, K::text_to_choice)) link.choice = choice->id;
  if (const auto* curve = find_kind(tag, K::curve_map)) link.curve = curve->id;
  // A link whose wiring no longer matches its rebuilt form was rewired by hand.
  auto rebuilt = tag;
  if (!build_data_link(doc, owner, link, rebuilt)) return std::nullopt;
  const auto wiring = [](const NodeGraphTag& graph, const Uuid& id) -> const PropertyGraphNode* { return graph_node(graph, id); };
  const auto* rebuilt_write = wiring(rebuilt, link.write);
  if (!rebuilt_write || rebuilt_write->inputs != write->inputs) return std::nullopt;
  return link;
}

std::optional<DataLinkSettings> data_link_settings(const NodeGraphTag& tag, const PropertyLink& link) {
  const auto* table = graph_node(tag, link.read);
  if (!table || table->kind != K::data_table) return std::nullopt;
  DataLinkSettings settings;
  settings.source = table->data_cell.source;
  settings.column = table->data_cell.column;
  settings.key_column = table->data_cell.key_column;
  settings.factorize = table->data_cell.factorize;
  settings.remap = !link.curve.empty();
  const auto row_by = graph_socket_value(*table, Uuid{std::string(kDataTableRowBy)}, GraphSocketAxis::none);
  const auto* mode = row_by ? std::get_if<std::string>(&*row_by) : nullptr;
  settings.row_by = !mode                    ? DataRowMode::index
                    : *mode == kDataRowByKey  ? DataRowMode::key
                    : *mode == kDataRowByPath ? DataRowMode::path
                                              : DataRowMode::index;
  settings.row = number_value(*table, kDataTableRowIndex).value_or(0.0);
  const auto interpolate = graph_socket_value(*table, Uuid{std::string(kDataTableInterpolate)}, GraphSocketAxis::none);
  const auto* blend = interpolate ? std::get_if<bool>(&*interpolate) : nullptr;
  settings.interpolate = blend && *blend;
  const auto key = graph_socket_value(*table, Uuid{std::string(kDataTableKey)}, GraphSocketAxis::none);
  if (const auto* text = key ? std::get_if<std::string>(&*key) : nullptr) settings.key = *text;
  const auto path = graph_socket_value(*table, Uuid{std::string(kDataTablePath)}, GraphSocketAxis::none);
  if (const auto* text = path ? std::get_if<std::string>(&*path) : nullptr) settings.path = *text;
  return settings;
}

bool set_data_link_settings(NodeGraphTag& tag, const PropertyLink& link, const DataLinkSettings& settings) {
  auto* table = graph_node_settings(tag, link.read);
  if (!table || table->kind != K::data_table) return false;
  if (!std::isfinite(settings.row) || settings.row < 0 || settings.row > kDataTableRowIndexMaximum) return false;
  table->data_cell.source = settings.source;
  table->data_cell.column = settings.column;
  table->data_cell.key_column = settings.key_column;
  table->data_cell.factorize = settings.factorize;
  const auto row_by = settings.row_by == DataRowMode::key    ? kDataRowByKey
                      : settings.row_by == DataRowMode::path ? kDataRowByPath
                                                             : kDataRowByIndex;
  set_value(*table, kDataTableRowBy, std::string(row_by));
  set_value(*table, kDataTableRowIndex, settings.row);
  set_value(*table, kDataTableInterpolate, settings.interpolate);
  set_value(*table, kDataTableKey, settings.key);
  set_value(*table, kDataTablePath, settings.path);
  return true;
}

AnimationPropertyAddress data_table_socket_address(const NodeGraphRef& ref, const Uuid& node, std::string_view socket) {
  return {ref.owner, graph_parameter_property(ref.tag, node, socket_key(socket))};
}

DataLinkAddresses data_link_addresses(const NodeGraphRef& ref, const PropertyLink& link) {
  return {data_table_socket_address(ref, link.read, kDataTableRowBy),
          data_table_socket_address(ref, link.read, kDataTableRowIndex),
          data_table_socket_address(ref, link.read, kDataTableInterpolate),
          data_table_socket_address(ref, link.read, kDataTableKey),
          data_table_socket_address(ref, link.read, kDataTableEmptyText),
          data_table_socket_address(ref, link.read, kDataTableEmptyNumber)};
}

bool retarget_data_header(Document& doc, const Uuid& source, const DataTable& before, const DataTable& after) {
  const double shift = before.header() == after.header() ? 0.0 : after.header() ? -1.0 : 1.0;
  const auto retitle = [&](GraphDataColumn& column) {
    const auto match = resolve_data_column(before, column);
    if (!match.column) return;
    column.position = static_cast<std::int32_t>(*match.column);
    column.title = *match.column < after.column_count() ? after.titles()[*match.column] : std::string{};
  };
  std::vector<std::pair<Uuid, std::string>> keyed;  // (owner, Row Index track property)
  for (const auto& owner : data_source_readers(doc, source)) {
    const auto* object = doc.object_of(owner);
    if (!object) continue;
    auto graphs = object->node_graphs;
    bool changed = false;
    for (auto& graph : graphs) {
      for (auto& node : graph.nodes) {
        if (node.kind != K::data_table || node.data_cell.source != source) continue;
        retitle(node.data_cell.column);
        retitle(node.data_cell.key_column);
        if (const auto row = number_value(node, kDataTableRowIndex))
          set_value(node, kDataTableRowIndex, std::clamp(*row + shift, 0.0, kDataTableRowIndexMaximum));
        keyed.emplace_back(owner, graph_parameter_property(graph.id, node.id, socket_key(kDataTableRowIndex)));
        changed = true;
      }
    }
    if (changed && !doc.replace_node_graphs(owner, std::move(graphs))) return false;
  }
  if (shift == 0.0 || keyed.empty()) return true;
  auto& tracks = doc.mutable_animation_tracks();
  for (auto& track : tracks) {
    const bool row_track = std::ranges::any_of(keyed, [&](const auto& item) {
      return item.first == track.owner && item.second == track.property;
    });
    if (!row_track) continue;
    for (auto& key : track.keys)
      if (auto* number = std::get_if<double>(&key.value)) *number = std::clamp(*number + shift, 0.0, kDataTableRowIndexMaximum);
  }
  return true;
}

}  // namespace vecto::core
