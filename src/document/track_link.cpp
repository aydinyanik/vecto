#include "vecto/core/track_link.hpp"

#include "node_preset_definitions.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"

#include <algorithm>
#include <array>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;

PropertyGraphNode make_node(K kind, Point position) {
  PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = kind; node.position = position;
  node.input_values = graph_input_defaults(kind);
  node.inputs.resize(std::max(node.inputs.size(), graph_node_type(kind)->input_count));
  node.input_outputs.resize(node.inputs.size());
  return node;
}
void connect(PropertyGraphNode& to, std::size_t port, const PropertyGraphNode& from, std::string socket = {}) {
  if (to.inputs.size() <= port) to.inputs.resize(port + 1);
  to.input_outputs.resize(to.inputs.size());
  to.inputs[port] = from.id; to.input_outputs[port] = std::move(socket);
}
const PropertyGraphNode* input_node(const NodeGraphTag& tag, const PropertyGraphNode& node, std::size_t port) {
  const auto& id = graph_input(node, port);
  return id ? graph_node(tag, *id) : nullptr;
}

const NodeGraphTag* definition(const Document& doc, bool vector) {
  const auto id = node_preset_definition_id("track_link", vector);
  const auto at = std::ranges::find(doc.node_groups(), id, &NodeGraphTag::preset);
  return at == doc.node_groups().end() ? nullptr : &*at;
}
const NodeGraphTag* definition_of(const Document& doc, const PropertyGraphNode& group) {
  if (group.kind != K::group) return nullptr;
  for (const bool vector : {false, true})
    if (const auto* found = definition(doc, vector); found && found->id == group.group_definition) return found;
  return nullptr;
}
std::optional<std::size_t> socket(const NodeGraphTag& group, std::string_view name) {
  const auto at = std::ranges::find(group.group_inputs, name, &GraphSocketDefinition::name);
  return at == group.group_inputs.end() ? std::nullopt : std::optional{static_cast<std::size_t>(at - group.group_inputs.begin())};
}
constexpr std::array<std::string_view, 6> kSockets{"Value", "Strength", "Track", "Valid", "Offset", "Add"};

// The Vec2D socket holding a component `property` ("transform.position.x" -> transform.position, X).
struct Component final { std::string socket; bool second{}; };
std::optional<Component> vector_component(std::span<const GraphWriteProperty> specs, std::string_view property) {
  for (const auto& spec : specs) {
    if (spec.second.empty() || spec.resource != GraphResourceType{}) continue;
    if (graph_property_first(spec) == property) return Component{spec.id, false};
    if (spec.second == property) return Component{spec.id, true};
  }
  return std::nullopt;
}
}  // namespace

std::optional<GraphWriteProperty> track_link_target(const Document& doc, const Uuid& owner, std::string_view property) {
  if (!doc.object_of(owner)) return std::nullopt;
  auto spec = graph_socket_property(graph_properties(doc, owner), property);
  if (!spec || spec->resource != GraphResourceType{} || spec->type != AnimationValueType::number) return std::nullopt;
  return spec;
}

bool track_link_vector(const GraphWriteProperty& target) noexcept { return !target.second.empty(); }

std::vector<TrackLinkOutput> track_link_outputs(const GraphWriteProperty& target) {
  using O = TrackLinkOutput;
  if (track_link_vector(target)) return {O::position};
  return {O::position_x, O::position_y, O::valid, O::quality};
}

std::string_view track_link_output_label(TrackLinkOutput output) noexcept {
  switch (output) {
    case TrackLinkOutput::position: return "Position";
    case TrackLinkOutput::position_x: return "Position X";
    case TrackLinkOutput::position_y: return "Position Y";
    case TrackLinkOutput::valid: return "Valid";
    case TrackLinkOutput::quality: return "Quality";
  }
  return "Position";
}

TrackLinkOutput track_link_default_output(const GraphWriteProperty& target) {
  if (track_link_vector(target)) return TrackLinkOutput::position;
  return target.id.ends_with(".y") || target.id.ends_with("_y") ? TrackLinkOutput::position_y : TrackLinkOutput::position_x;
}

TrackSampleSpace track_link_default_space(const GraphWriteProperty& target) {
  return target.id == kGraphPosition || target.id == kTransformPositionX || target.id == kTransformPositionY
             ? TrackSampleSpace::destination_parent : TrackSampleSpace::destination_local;
}

bool track_link_cage(const Document& doc, const Uuid& owner, const GraphWriteProperty& target) {
  // Destinations mode reads absolute local positions: the track maps straight in, in pixels.
  const auto* bend = doc.find_bend(owner);
  return bend && bend->kind == DeformerKind::envelope && target.id.starts_with("envelope.") &&
         bend->envelope_coordinate_mode == EnvelopeCoordinateMode::normalized;
}

bool track_link_pixels(const Document& doc, const Uuid& owner, const PropertyLink& link) {
  const auto target = track_link_target(doc, owner, link.target);
  const bool position = link.output == TrackLinkOutput::position || link.output == TrackLinkOutput::position_x ||
                        link.output == TrackLinkOutput::position_y;
  return target && position && !track_link_cage(doc, owner, *target);
}

bool track_link_tag(const NodeGraphTag& tag) noexcept {
  return tag.preset == kPropertyLinkPreset &&
         std::ranges::any_of(tag.nodes, [](const PropertyGraphNode& node) { return graph_is_track_sample(node.kind); });
}

bool ensure_track_link_groups(Document& doc) {
  auto groups = doc.node_groups();
  bool added{};
  for (const bool vector : {false, true})
    if (!definition(doc, vector)) { groups.push_back(build_track_link_group(vector)); added = true; }
  return !added || doc.replace_node_groups(std::move(groups));
}

std::optional<NodeGraphTag> make_track_link(Document& doc, const Uuid& owner, std::string_view property) {
  const auto target = track_link_target(doc, owner, property);
  if (!target || !ensure_track_link_groups(doc)) return std::nullopt;
  NodeGraphTag tag;
  tag.id = make_uuid_v7();
  tag.preset = std::string(kPropertyLinkPreset);
  tag.name = "Track Link · " + target->label;
  PropertyLink link;
  link.target = target->id;
  link.track = TrackRef{};
  link.output = track_link_default_output(*target);
  link.space = track_link_default_space(*target);
  link.read = make_uuid_v7(); link.mix = make_uuid_v7(); link.write = make_uuid_v7();
  if (!build_track_link(doc, owner, link, tag)) return std::nullopt;
  return tag;
}

bool build_track_link(const Document& doc, const Uuid& owner, const PropertyLink& link, NodeGraphTag& tag) {
  const auto target = track_link_target(doc, owner, link.target);
  if (!target || !link.track || link.mode == PropertyLinkMode::multiply) return false;
  const bool vector = track_link_vector(*target);
  const auto outputs = track_link_outputs(*target);
  if (std::ranges::find(outputs, link.output) == outputs.end()) return false;
  const auto* group_definition = definition(doc, vector);
  if (!group_definition) return false;
  std::array<std::size_t, kSockets.size()> port{};
  for (std::size_t i = 0; i < kSockets.size(); ++i) {
    const auto at = socket(*group_definition, kSockets[i]);
    if (!at) return false;
    port[i] = *at;
  }
  std::vector<PropertyGraphNode> nodes;
  // The Track Sample keeps its identity (and so its keyed Hold and mode) across rewiring.
  const auto* old_sample = link.read.empty() ? nullptr : graph_node(tag, link.read);
  auto sample = old_sample && graph_is_track_sample(old_sample->kind) ? *old_sample : make_node(K::track_sample, {0, 0});
  if (!link.read.empty()) sample.id = link.read;
  sample.kind = track_sample_kind(link.space);
  set_graph_track(sample, link.track->tracker.empty() ? std::nullopt : link.track);
  sample.name.clear();
  if (!link.track->tracker.empty())
    if (const auto* tracker = doc.motion_tracking.find(link.track->tracker))
      if (const auto* point = tracker->points.find(link.track->track)) sample.name = point->name;
  nodes.push_back(sample);
  // The incoming value: the writer below this tag in the stack, or the property's animation.
  auto read = make_node(K::read_animated, {0, 480});
  read.scope = graph_property_scope(target->id);
  configure_graph_properties(doc, owner, read);
  nodes.push_back(read);
  const auto own_component = vector ? std::nullopt : vector_component(graph_properties(doc, owner), target->id);
  // The tracked value in the property's units.
  PropertyGraphNode track_source = sample;
  std::string track_socket(kTrackSamplePosition);
  const bool position = link.output == TrackLinkOutput::position || link.output == TrackLinkOutput::position_x ||
                        link.output == TrackLinkOutput::position_y;
  if (position && track_link_cage(doc, owner, *target)) {
    // Envelope corners are normalised in the cage: local position / (Cage W, Cage H).
    auto size = make_node(K::vector2, {320, 480});
    connect(size, 0, read, std::string(kBendWidth));
    connect(size, 1, read, std::string(kBendHeight));
    auto cage = make_node(K::vector_divide, {320, 0});
    connect(cage, 0, sample, track_socket);
    connect(cage, 1, size);
    nodes.push_back(size);
    nodes.push_back(cage);
    track_source = cage; track_socket.clear();
  }
  if (!vector) {
    if (link.output == TrackLinkOutput::valid) {
      auto number = make_node(K::to_number, {600, 0});
      connect(number, 0, sample, std::string(kTrackSampleValid));
      nodes.push_back(number);
      track_source = number; track_socket.clear();
    } else if (link.output == TrackLinkOutput::quality) {
      track_socket = std::string(kTrackSampleQuality);
    } else {
      auto component = make_node(link.output == TrackLinkOutput::position_y ? K::vector_y : K::vector_x, {600, 0});
      connect(component, 0, track_source, track_socket);
      nodes.push_back(component);
      track_source = component; track_socket.clear();
    }
  }
  // The Track Link group keeps its identity, Strength and Offset (and their keys).
  const auto* old_group = link.mix.empty() ? nullptr : graph_node(tag, link.mix);
  auto group = old_group && old_group->kind == K::group && old_group->group_definition == group_definition->id
                   ? *old_group : make_node(K::group, {880, 0});
  if (!link.mix.empty()) group.id = link.mix;
  group.group_definition = group_definition->id;
  std::ranges::fill(group.inputs, std::nullopt);
  configure_graph_group(doc, group);
  group.inputs.resize(std::max(group.inputs.size(), group_definition->group_inputs.size()));
  group.input_outputs.assign(group.inputs.size(), {});
  if (own_component) {
    auto incoming = make_node(own_component->second ? K::vector_y : K::vector_x, {320, 640});
    connect(incoming, 0, read, own_component->socket);
    nodes.push_back(incoming);
    connect(group, port[0], incoming);
  } else {
    connect(group, port[0], read, target->id);
  }
  connect(group, port[2], track_source, track_socket);
  if (position) {
    connect(group, port[3], sample, std::string(kTrackSampleValid));
  } else {
    // Valid and Quality are themselves defined on every frame: no fallback to the incoming value.
    auto always = make_node(K::boolean, {600, 300});
    always.boolean_values[0] = true;
    nodes.push_back(always);
    connect(group, port[3], always);
  }
  auto mode = make_node(K::boolean, {600, 440});
  mode.boolean_values[0] = link.mode == PropertyLinkMode::add;
  nodes.push_back(mode);
  connect(group, port[5], mode);
  nodes.push_back(group);
  // The Write node keeps its identity.
  const auto* old_write = link.write.empty() ? nullptr : graph_node(tag, link.write);
  auto write = old_write && old_write->kind == K::write_property ? *old_write : make_node(K::write_property, {1180, 0});
  if (!link.write.empty()) write.id = link.write;
  write.reference = {};
  write.scope = graph_property_scope(target->id);
  std::ranges::fill(write.inputs, std::nullopt);
  write.input_outputs.assign(write.inputs.size(), {});
  configure_graph_properties(doc, owner, write);
  auto at = graph_property_port(write, target->id);
  if (at == write.input_properties.size()) write.input_properties.push_back(target->id);
  write.inputs.resize(std::max(write.inputs.size(), write.input_properties.size()));
  write.input_outputs.resize(write.inputs.size());
  connect(write, at, group, group_definition->group_outputs.front().id.text());
  nodes.push_back(write);
  tag.nodes = std::move(nodes);
  tag.preset = std::string(kPropertyLinkPreset);
  if (tag.name.starts_with("Track Link · ")) {
    tag.name = "Track Link · ";
    if (!link.track->tracker.empty())
      if (const auto* tracker = doc.motion_tracking.find(link.track->tracker))
        if (const auto* point = tracker->points.find(link.track->track))
          tag.name += std::string(doc.name_of(link.track->tracker)) + " " + point->name + " → ";
    tag.name += target->label;
  }
  return true;
}

std::optional<PropertyLink> parse_track_link(const Document& doc, const Uuid&, const NodeGraphTag& tag) {
  if (!track_link_tag(tag)) return std::nullopt;
  const PropertyGraphNode* write{};
  for (const auto& node : tag.nodes)
    if (node.kind == K::write_property) {
      if (write) return std::nullopt;
      write = &node;
    }
  if (!write) return std::nullopt;
  std::optional<std::size_t> at;
  for (std::size_t i = 0; i < write->input_properties.size(); ++i)
    if (graph_input(*write, i)) {
      if (at) return std::nullopt;
      at = i;
    }
  if (!at) return std::nullopt;
  const auto* group = input_node(tag, *write, *at);
  const auto* group_definition = group ? definition_of(doc, *group) : nullptr;
  if (!group_definition) return std::nullopt;
  const auto port = [&](std::string_view name) { return socket(*group_definition, name); };
  const auto track_port = port("Track"), add_port = port("Add");
  if (!track_port || !add_port) return std::nullopt;
  PropertyLink link;
  link.write = write->id;
  link.target = write->input_properties[*at];
  link.mix = group->id;
  const auto* add = input_node(tag, *group, *add_port);
  if (!add || add->kind != K::boolean) return std::nullopt;
  link.mode = add->boolean_values[0] ? PropertyLinkMode::add : PropertyLinkMode::replace;
  // Walk back from the group's Track: [component | to Number] ← [÷ cage] ← Track Sample.
  const auto* node = input_node(tag, *group, *track_port);
  std::string_view socket_name = graph_input_output(*group, *track_port);
  link.output = TrackLinkOutput::position;
  if (node && (node->kind == K::vector_x || node->kind == K::vector_y)) {
    link.output = node->kind == K::vector_x ? TrackLinkOutput::position_x : TrackLinkOutput::position_y;
    socket_name = graph_input_output(*node, 0);
    node = input_node(tag, *node, 0);
  } else if (node && node->kind == K::to_number) {
    link.output = TrackLinkOutput::valid;
    socket_name = graph_input_output(*node, 0);
    node = input_node(tag, *node, 0);
  } else if (node && graph_is_track_sample(node->kind) && socket_name == kTrackSampleQuality) {
    link.output = TrackLinkOutput::quality;
  }
  if (node && node->kind == K::vector_divide) {
    socket_name = graph_input_output(*node, 0);
    node = input_node(tag, *node, 0);
  }
  if (!node || !graph_is_track_sample(node->kind)) return std::nullopt;
  link.read = node->id;
  link.space = *track_sample_space(node->kind);
  link.track = graph_track_of(*node).value_or(TrackRef{});
  return link;
}

std::vector<AnimationPropertyAddress> track_link_offset_addresses(const Document& doc, const NodeGraphRef& ref, const PropertyLink& link) {
  const auto* tag = node_graph(doc, ref);
  const auto* group = tag ? graph_node(*tag, link.mix) : nullptr;
  const auto* group_definition = group ? definition_of(doc, *group) : nullptr;
  const auto at = group_definition ? socket(*group_definition, "Offset") : std::nullopt;
  if (!at) return {};
  const auto field = "socket." + group_definition->group_inputs[*at].id.text();
  if (group_definition->group_inputs[*at].type != GraphSocketType::vector2)
    return {{ref.owner, graph_parameter_property(ref.tag, link.mix, field)}};
  return {{ref.owner, graph_parameter_property(ref.tag, link.mix, field + ".x")},
          {ref.owner, graph_parameter_property(ref.tag, link.mix, field + ".y")}};
}

std::optional<AnimationPropertyAddress> track_link_strength_address(const Document& doc, const NodeGraphRef& ref, const PropertyLink& link) {
  const auto* tag = node_graph(doc, ref);
  const auto* group = tag ? graph_node(*tag, link.mix) : nullptr;
  const auto* group_definition = group ? definition_of(doc, *group) : nullptr;
  const auto at = group_definition ? socket(*group_definition, "Strength") : std::nullopt;
  if (!at) return std::nullopt;
  return AnimationPropertyAddress{ref.owner, graph_parameter_property(ref.tag, link.mix, "socket." + group_definition->group_inputs[*at].id.text())};
}

AnimationPropertyAddress track_link_hold_address(const NodeGraphRef& ref, const PropertyLink& link) {
  return {ref.owner, graph_parameter_property(ref.tag, link.read, "boolean.0")};
}

AnimationPropertyAddress track_link_solved_point_address(const NodeGraphRef& ref, const PropertyLink& link) {
  return {ref.owner, graph_parameter_property(ref.tag, link.read, "boolean.1")};
}

std::optional<Point> track_link_offset(const Document& doc, const NodeGraphTag& tag, const PropertyLink& link) {
  const auto* group = graph_node(tag, link.mix);
  const auto* group_definition = group ? definition_of(doc, *group) : nullptr;
  const auto at = group_definition ? socket(*group_definition, "Offset") : std::nullopt;
  if (!at) return std::nullopt;
  const auto id = group_definition->group_inputs[*at].id;
  for (const auto& value : group->group_values)
    if (value.socket == id)
      if (const auto* x = std::get_if<double>(&value.value)) return Point{*x, value.y};
  return std::nullopt;
}

bool set_track_link_offset(const Document& doc, NodeGraphTag& tag, const PropertyLink& link, Point offset) {
  auto* group = graph_node(tag, link.mix);
  const auto* group_definition = group ? definition_of(doc, *group) : nullptr;
  const auto at = group_definition ? socket(*group_definition, "Offset") : std::nullopt;
  if (!at) return false;
  const auto& spec = group_definition->group_inputs[*at];
  const bool vector = spec.type == GraphSocketType::vector2;
  for (auto& value : group->group_values)
    if (value.socket == spec.id) {
      value.value = std::clamp(offset.x, spec.minimum, spec.maximum);
      value.y = vector ? std::clamp(offset.y, spec.minimum, spec.maximum) : 0.0;
      return true;
    }
  return false;
}

}  // namespace vecto::core
