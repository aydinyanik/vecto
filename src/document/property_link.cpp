#include "vecto/core/property_link.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"

#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/track_link.hpp"
#include "vecto/core/data_link.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;

PropertyGraphNode make_node(K kind, Point position) {
  PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = kind; node.position = position;
  node.input_values = graph_input_defaults(kind);
  node.inputs.resize(std::max(node.inputs.size(), graph_node_type(kind)->input_count));
  return node;
}

void connect(PropertyGraphNode& to, std::size_t port, const PropertyGraphNode& from, std::string socket = {}) {
  if (to.inputs.size() <= port) to.inputs.resize(port + 1);
  to.input_outputs.resize(to.inputs.size());
  to.inputs[port] = from.id; to.input_outputs[port] = std::move(socket);
}

void disconnect_all(PropertyGraphNode& node) {
  std::ranges::fill(node.inputs, std::nullopt);
  node.input_outputs.assign(node.inputs.size(), {});
}

const PropertyGraphNode* input_node(const NodeGraphTag& tag, const PropertyGraphNode& node, std::size_t port) {
  const auto& id = graph_input(node, port);
  return id ? graph_node(tag, *id) : nullptr;
}

// The Vec2D socket that holds `property` as its X or Y component.
struct Component final { std::string socket; bool second{}; };
std::optional<Component> vector_component(std::span<const GraphWriteProperty> specs, std::string_view property) {
  for (const auto& spec : specs) {
    if (spec.second.empty() || spec.resource != GraphResourceType{}) continue;
    if (graph_property_first(spec) == property) return Component{spec.id, false};
    if (spec.second == property) return Component{spec.id, true};
  }
  return {};
}

bool numeric_source(AnimationValueType type) noexcept {
  return type == AnimationValueType::number || type == AnimationValueType::integer || type == AnimationValueType::boolean;
}

// A pair links whole only when its socket id resolves to it: "transform.rotation" is plain
// Rotation, not the pair of 3D Rotation X/Y, so that pair keeps per-component links.
bool addressable_pair(std::span<const GraphWriteProperty> specs, const GraphWriteProperty& pair) {
  const auto at = std::ranges::find(specs, pair.id, &GraphWriteProperty::id);
  return at != specs.end() && !at->second.empty();
}

// An existing node with this identity and kind (its keys and curve stay), else a new one.
PropertyGraphNode keep_node(const NodeGraphTag& tag, const Uuid& id, K kind, Point at) {
  if (const auto* old = id.empty() ? nullptr : graph_node(tag, id); old && old->kind == kind) return *old;
  auto node = make_node(kind, at);
  if (!id.empty()) node.id = id;
  return node;
}

// Identity over the source's natural range; the caller adds the offset to Output Min/Max.
void set_identity_range(std::pair<double, double> range, PropertyGraphNode& curve) {
  const auto [low, high] = range;
  curve.input_values[1] = low; curve.input_values[2] = high;
  curve.input_values[3] = low; curve.input_values[4] = high;
}

// Generated names follow the wiring; a renamed link keeps its name.
void name_link(const Document& doc, const Uuid& owner, const PropertyLink& link, const GraphWriteProperty& target,
               NodeGraphTag& tag) {
  if (!tag.name.starts_with("Link · ")) return;
  tag.name = "Link · ";
  if (link.source && !link.source_property.empty()) {
    const auto sources = property_link_sources(doc, owner, target, *link.source);
    const auto at = std::ranges::find(sources, link.source_property, &PropertyLinkSource::id);
    std::string label = at == sources.end() ? link.source_property : at->label;
    if (const auto group = label.find(" · "); group != std::string::npos) label.erase(0, group + std::string_view(" · ").size());
    tag.name += std::string(doc.name_of(*link.source)) + " " + label + " → ";
  }
  tag.name += target.label;
}

// The Write's input walked back to its source:
// [Add/Multiply] ← [Curve Map] ← [component / to Number] ← Read · Result.
struct LinkChain final {
  PropertyLinkMode mode{PropertyLinkMode::replace};
  Uuid curve;
  std::optional<K> extract;
  const PropertyGraphNode* read{};
  std::string socket;
};
std::optional<LinkChain> link_chain(const NodeGraphTag& tag, const PropertyGraphNode& from, std::size_t port) {
  LinkChain chain;
  const PropertyGraphNode* consumer = &from;
  std::size_t consumer_port = port;
  const auto* node = input_node(tag, from, port);
  if (node && (node->kind == K::add || node->kind == K::multiply)) {
    chain.mode = node->kind == K::add ? PropertyLinkMode::add : PropertyLinkMode::multiply;
    consumer = node; consumer_port = 1;
    node = input_node(tag, *node, 1);
  }
  if (node && node->kind == K::curve_map) {
    chain.curve = node->id;
    consumer = node; consumer_port = 0;
    node = input_node(tag, *node, 0);
  } else if (chain.mode != PropertyLinkMode::replace) {
    return {};
  }
  if (node && (node->kind == K::vector_x || node->kind == K::vector_y || node->kind == K::to_number)) {
    chain.extract = node->kind;
    consumer = node; consumer_port = 0;
    node = input_node(tag, *node, 0);
  }
  if (!node || node->kind != K::read_result) return {};
  chain.read = node;
  chain.socket = std::string(graph_input_output(*consumer, consumer_port));
  return chain;
}

// A whole-vector link's nodes between the Read and the Write:
// Curve Map → Add Offset → [Add/Multiply with the own pair].
struct VectorChain final {
  PropertyLinkMode mode{PropertyLinkMode::replace};
  const PropertyGraphNode* read{}, *curve{}, *offset{};
};
std::optional<VectorChain> vector_chain(const NodeGraphTag& tag, const PropertyGraphNode& write, std::size_t port) {
  VectorChain chain;
  const auto* sum = input_node(tag, write, port);
  if (sum && sum->kind == K::vector_multiply) {
    chain.mode = PropertyLinkMode::multiply;
    sum = input_node(tag, *sum, 1);
  } else if (sum && sum->kind == K::vector_add) {
    // Add mode nests the Offset sum in port 1; in Replace mode port 1 is the Offset itself.
    if (const auto* inner = input_node(tag, *sum, 1); inner && inner->kind == K::vector_add) {
      chain.mode = PropertyLinkMode::add;
      sum = inner;
    }
  }
  if (!sum || sum->kind != K::vector_add) return {};
  chain.curve = input_node(tag, *sum, 0);
  chain.offset = input_node(tag, *sum, 1);
  if (!chain.curve || chain.curve->kind != K::curve_map || !chain.offset || chain.offset->kind != K::vector2) return {};
  chain.read = input_node(tag, *chain.curve, 0);
  if (!chain.read || chain.read->kind != K::read_result) return {};
  return chain;
}

bool build_vector_link(const Document& doc, const Uuid& owner, const PropertyLink& link, const GraphWriteProperty& target,
                       NodeGraphTag& tag) {
  const bool sourced = link.source && !link.source_property.empty();
  std::optional<GraphWriteProperty> source;
  if (sourced) {
    const auto specs = graph_read_properties(doc, *link.source);
    const auto at = std::ranges::find(specs, link.source_property, &GraphWriteProperty::id);
    if (at == specs.end() || at->second.empty() || at->resource != GraphResourceType{}) return false;
    source = *at;
  }
  const auto previous = property_link(doc, owner, tag);
  const bool resourced = !previous || previous->source != link.source || previous->source_property != link.source_property;
  // Until a source is picked the Read is unresolved, so the Write fails and both axes keep their incoming value.
  auto read = keep_node(tag, link.read, K::read_result, {0, 120});
  read.reference = {true, link.source.value_or(Uuid{}), {}};
  read.scope = graph_property_scope(graph_property_first(source ? *source : target));
  configure_graph_properties(doc, owner, read);
  const std::string socket = sourced ? link.source_property : target.id;
  std::vector<PropertyGraphNode> nodes{read};
  auto write = keep_node(tag, link.write, K::write_property, {900, 120});
  write.reference = {};
  write.scope = graph_property_scope(graph_property_first(target));
  disconnect_all(write);
  configure_graph_properties(doc, owner, write);
  const auto port = graph_property_port(write, target.id);
  if (port == write.input_properties.size()) write.input_properties.push_back(target.id);
  write.inputs.resize(std::max(write.inputs.size(), write.input_properties.size()));
  write.input_outputs.resize(write.inputs.size());
  auto curve = keep_node(tag, link.curve, K::curve_map, {220, 120});
  if (sourced && (resourced || !graph_node(tag, curve.id))) {
    // One range for both axes: it spans both, so neither axis clamps early.
    const auto x = property_link_source_range(doc, *link.source, graph_property_first(*source));
    const auto y = property_link_source_range(doc, *link.source, source->second);
    set_identity_range({std::min(x.first, y.first), std::max(x.second, y.second)}, curve);
  }
  if (curve.shape_profile.empty()) curve.shape_profile = default_curve_map_profile();
  disconnect_all(curve);
  connect(curve, 0, read, socket);
  nodes.push_back(curve);
  auto offset = keep_node(tag, link.offset, K::vector2, {220, 360});
  offset.name = "Offset";
  if (resourced) offset.input_values[0] = offset.input_values[1] = 0;
  nodes.push_back(offset);
  auto sum = make_node(K::vector_add, {480, 120});
  connect(sum, 0, curve);
  connect(sum, 1, offset);
  nodes.push_back(sum);
  if (link.mode == PropertyLinkMode::replace) {
    connect(write, port, sum);
  } else {
    // The incoming value: the writer below this tag in the stack, or the animation.
    auto own = make_node(K::read_animated, {480, 360});
    own.scope = write.scope;
    configure_graph_properties(doc, owner, own);
    nodes.push_back(own);
    auto op = make_node(link.mode == PropertyLinkMode::add ? K::vector_add : K::vector_multiply, {700, 120});
    connect(op, 0, own, target.id);
    connect(op, 1, sum);
    nodes.push_back(op);
    connect(write, port, op);
  }
  nodes.push_back(write);
  tag.nodes = std::move(nodes);
  tag.preset = std::string(kPropertyLinkPreset);
  name_link(doc, owner, link, target, tag);
  return true;
}
}  // namespace

std::string_view property_link_mode_name(PropertyLinkMode mode) noexcept {
  switch (mode) {
    case PropertyLinkMode::replace: return "Replace";
    case PropertyLinkMode::add: return "Add";
    case PropertyLinkMode::multiply: return "Multiply";
  }
  return "Replace";
}

std::optional<GraphWriteProperty> property_link_target(const Document& doc, const Uuid& owner, std::string_view property) {
  if (!doc.object_of(owner)) return {};
  auto spec = graph_socket_property(graph_properties(doc, owner), property);
  if (!spec || spec->resource != GraphResourceType{}) return {};
  return spec;
}

bool property_link_numeric(const GraphWriteProperty& target) noexcept {
  return target.type == AnimationValueType::number;
}

bool property_link_vector(const GraphWriteProperty& target) noexcept { return !target.second.empty(); }

std::optional<GraphWriteProperty> property_link_whole_vector(const Document& doc, const Uuid& owner, std::string_view component) {
  const auto specs = graph_properties(doc, owner);
  for (const auto& spec : specs) {
    if (spec.second.empty() || spec.resource != GraphResourceType{}) continue;
    if (graph_property_first(spec) != component && spec.second != component) continue;
    if (!addressable_pair(specs, spec)) return {};
    return spec;
  }
  return {};
}

std::vector<PropertyLinkSource> property_link_sources(const Document& doc, const Uuid& owner,
    const GraphWriteProperty& target, const Uuid& source) {
  std::vector<PropertyLinkSource> result;
  if (!doc.object_of(source)) return result;
  const bool numeric = property_link_numeric(target);
  const bool vector = property_link_vector(target);
  // A property cannot drive itself.
  const auto add = [&](std::string id, std::string label) {
    if (source == owner && graph_properties_overlap(doc, owner, id, target.id)) return;
    result.push_back({std::move(id), std::move(label)});
  };
  const auto specs = graph_read_properties(doc, source);
  for (const auto& spec : specs) {
    if (spec.resource != GraphResourceType{}) continue;
    const auto label = spec.group + " · " + spec.label;
    if (vector) {
      if (!spec.second.empty() && addressable_pair(specs, spec)) add(spec.id, label);
    } else if (!spec.second.empty()) {
      if (!numeric) continue;
      add(graph_property_first(spec), label + " X");
      add(spec.second, label + " Y");
    } else if (numeric ? numeric_source(spec.type) : spec.type == target.type) {
      add(spec.id, label);
    }
  }
  return result;
}

std::string property_link_default_source(const Document& doc, const Uuid& owner, const GraphWriteProperty& target,
                                         const Uuid& source) {
  const auto sources = property_link_sources(doc, owner, target, source);
  if (sources.empty()) return {};
  const auto has = [&](std::string_view id) { return std::ranges::find(sources, id, &PropertyLinkSource::id) != sources.end(); };
  // A control's value or a custom property is what a rig exposes for driving.
  if (const auto* display = null_display_of(doc, source); display && null_control_shape(display->shape)) {
    if (has(kNullControlX)) return std::string(kNullControlX);
    const auto whole = kNullControlX.substr(0, kNullControlX.size() - 2);
    if (has(whole)) return std::string(whole);
  }
  for (const auto& candidate : sources)
    if (candidate.id.starts_with(kCustomPropertyPrefix)) return candidate.id;
  if (has(target.id)) return target.id;
  return sources.front().id;
}

std::pair<double, double> property_link_source_range(const Document& doc, const Uuid& source, std::string_view property) {
  // Graph values stay within ±100000; unbounded properties span ±10000, leaving room for the offset.
  const auto span = [](double low, double high, double limit = 100000) {
    low = std::clamp(low, -limit, limit); high = std::clamp(high, -limit, limit);
    return low == high ? std::pair{low, low < limit ? low + 1 : low - 1} : std::pair{low, high};
  };
  if (const auto id = custom_property_id(property))
    if (const auto* custom = doc.custom_properties.find(source, *id)) {
      if (custom->type == CustomPropertyType::number) return span(custom->minimum, custom->maximum);
      return {0, 1};
    }
  if (const auto* display = null_display_of(doc, source)) {
    if (property == kNullControlX) return span(display->minimum_x, display->maximum_x);
    if (property == kNullControlY) return span(display->minimum_y, display->maximum_y);
  }
  if (const auto spec = graph_socket_property(graph_read_properties(doc, source), property)) {
    if (spec->type == AnimationValueType::boolean) return {0, 1};
    if (std::isfinite(spec->minimum) && std::isfinite(spec->maximum) && spec->minimum < spec->maximum)
      return span(spec->minimum, spec->maximum, 10000);
  }
  return {0, 1};
}

std::vector<PropertyLinkChannel> property_link_channels(const Document& doc, const Uuid& owner, const PropertyLink& link) {
  if (link.offset.empty()) return {{link.target, false}};
  const auto target = property_link_target(doc, owner, link.target);
  if (!target || !property_link_vector(*target)) return {};
  return {{graph_property_first(*target), false}, {target->second, true}};
}

std::optional<PropertyLink> property_link(const Document& doc, const Uuid& owner, const NodeGraphTag& tag) {
  if (tag.preset != kPropertyLinkPreset) return {};
  if (track_link_tag(tag)) return parse_track_link(doc, owner, tag);
  if (data_link_tag(tag)) return parse_data_link(doc, owner, tag);
  const PropertyGraphNode* write{};
  for (const auto& node : tag.nodes)
    if (node.kind == K::write_property) {
      if (write) return {};
      write = &node;
    }
  if (!write) return {};
  std::optional<std::size_t> port;
  for (std::size_t i = 0; i < write->input_properties.size(); ++i)
    if (graph_input(*write, i)) {
      if (port) return {};
      port = i;
    }
  if (!port) return {};
  PropertyLink link;
  link.write = write->id;
  link.target = write->input_properties[*port];
  const auto set_source = [&](const PropertyGraphNode& read) {
    link.read = read.id;
    if (read.reference.absolute && !read.reference.target.empty()) link.source = read.reference.target;
    return link.source && doc.object_of(*link.source);
  };
  if (const auto chain = vector_chain(tag, *write, *port)) {
    link.mode = chain->mode;
    link.curve = chain->curve->id;
    link.offset = chain->offset->id;
    if (set_source(*chain->read)) link.source_property = std::string(graph_input_output(*chain->curve, 0));
    return link;
  }
  const auto chain = link_chain(tag, *write, *port);
  if (!chain) return {};
  link.mode = chain->mode;
  link.curve = chain->curve;
  if (!set_source(*chain->read)) return link;
  link.source_property = chain->socket;
  if (chain->extract == K::vector_x || chain->extract == K::vector_y)
    if (const auto spec = graph_socket_property(graph_read_properties(doc, *link.source), chain->socket); spec && !spec->second.empty())
      link.source_property = chain->extract == K::vector_x ? graph_property_first(*spec) : spec->second;
  return link;
}

std::optional<NodeGraphTag> make_property_link(const Document& doc, const Uuid& owner, std::string_view property) {
  const auto target = property_link_target(doc, owner, property);
  if (!target) return {};
  NodeGraphTag tag;
  tag.id = make_uuid_v7();
  tag.preset = std::string(kPropertyLinkPreset);
  tag.name = "Link · " + target->label;
  PropertyLink link;
  link.target = target->id;
  link.read = make_uuid_v7(); link.curve = make_uuid_v7(); link.write = make_uuid_v7();
  if (property_link_vector(*target)) link.offset = make_uuid_v7();
  if (!build_property_link(doc, owner, link, tag)) return {};
  return tag;
}

bool build_property_link(const Document& doc, const Uuid& owner, const PropertyLink& link, NodeGraphTag& tag) {
  if (link.track) return build_track_link(doc, owner, link, tag);
  if (link.data) return build_data_link(doc, owner, link, tag);
  const auto target = property_link_target(doc, owner, link.target);
  if (!target || (link.source && !doc.object_of(*link.source))) return false;
  if (property_link_vector(*target)) return build_vector_link(doc, owner, link, *target, tag);
  const bool numeric = property_link_numeric(*target);
  const auto previous = property_link(doc, owner, tag);
  const auto keep = [&](const Uuid& id, K kind, Point at) { return keep_node(tag, id, kind, at); };
  std::vector<PropertyGraphNode> nodes;
  // The source value: a picked socket, or one component of a Vec2D socket, as a Number
  // for a numeric target. Until a source is picked the Read is unresolved, so the
  // Write fails and the property keeps its incoming value.
  std::string socket = link.source && !link.source_property.empty() ? link.source_property : target->id;
  auto read = keep(link.read, K::read_result, {0, 0});
  read.reference = {true, link.source.value_or(Uuid{}), {}};
  read.scope = graph_property_scope(socket);
  configure_graph_properties(doc, owner, read);
  nodes.push_back(read);
  std::optional<PropertyGraphNode> extract;
  if (link.source && !link.source_property.empty()) {
    const auto specs = graph_read_properties(doc, *link.source);
    if (const auto component = vector_component(specs, link.source_property)) {
      if (!numeric) return false;
      extract = make_node(component->second ? K::vector_y : K::vector_x, {220, 0});
      connect(*extract, 0, read, component->socket);
    } else {
      const auto spec = std::ranges::find(specs, link.source_property, &GraphWriteProperty::id);
      if (spec == specs.end() || (numeric ? !numeric_source(spec->type) : spec->type != target->type)) return false;
      if (numeric && spec->type != AnimationValueType::number) {
        extract = make_node(K::to_number, {220, 0});
        connect(*extract, 0, read, link.source_property);
      }
    }
    if (extract) nodes.push_back(*extract);
  }
  const auto wire_source = [&](PropertyGraphNode& to, std::size_t port) {
    if (extract) connect(to, port, *extract);
    else connect(to, port, read, socket);
  };
  auto write = keep(link.write, K::write_property, {940, 0});
  write.reference = {};
  write.scope = graph_property_scope(target->id);
  disconnect_all(write);
  configure_graph_properties(doc, owner, write);
  auto port = graph_property_port(write, target->id);
  if (port == write.input_properties.size()) write.input_properties.push_back(target->id);
  write.inputs.resize(std::max(write.inputs.size(), write.input_properties.size()));
  write.input_outputs.resize(write.inputs.size());
  if (!numeric) {
    wire_source(write, port);
  } else {
    auto curve = keep(link.curve, K::curve_map, {440, 0});
    const bool fresh = !graph_node(tag, curve.id);
    const bool resourced = !previous || previous->source != link.source || previous->source_property != link.source_property;
    if (link.source && !link.source_property.empty() && (fresh || resourced))
      set_identity_range(property_link_source_range(doc, *link.source, link.source_property), curve);
    if (curve.shape_profile.empty()) curve.shape_profile = default_curve_map_profile();
    disconnect_all(curve);
    wire_source(curve, 0);
    nodes.push_back(curve);
    if (link.mode == PropertyLinkMode::replace) {
      connect(write, port, curve);
    } else {
      // The incoming value: the writer below this tag in the stack, or the animation.
      auto own = make_node(K::read_animated, {440, 240});
      own.scope = write.scope;
      configure_graph_properties(doc, owner, own);
      nodes.push_back(own);
      auto op = make_node(link.mode == PropertyLinkMode::add ? K::add : K::multiply, {700, 0});
      if (const auto component = vector_component(graph_properties(doc, owner), target->id)) {
        auto own_component = make_node(component->second ? K::vector_y : K::vector_x, {600, 240});
        connect(own_component, 0, own, component->socket);
        connect(op, 0, own_component);
        nodes.push_back(own_component);
      } else {
        connect(op, 0, own, target->id);
      }
      connect(op, 1, curve);
      nodes.push_back(op);
      connect(write, port, op);
    }
  }
  nodes.push_back(write);
  tag.nodes = std::move(nodes);
  tag.preset = std::string(kPropertyLinkPreset);
  name_link(doc, owner, link, *target, tag);
  return true;
}

}  // namespace vecto::core
