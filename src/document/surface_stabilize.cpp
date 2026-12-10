#include "vecto/core/surface_stabilize.hpp"

#include "vecto/core/corner_pin.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/surface_pin.hpp"

#include <algorithm>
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
constexpr std::string_view kEffectPrefix = "effect.";
}  // namespace

std::optional<NodeGraphTag> make_surface_stabilize(const Document& doc, const Uuid& owner, const Uuid& effect, const TrackRef& surface,
                                                   double reference) {
  const auto* tracker = doc.motion_tracking.find(surface.tracker);
  const auto* track = tracker ? tracker->points.find(surface.track) : nullptr;
  if (!track || !track->surface) return std::nullopt;
  // The corners and the mode (no lens: the warp is a plain homography of the plate).
  const auto all = surface_pin_properties(effect);
  const std::array<std::string, 5> properties{all[0], all[1], all[2], all[3], all[4]};
  const auto scope = graph_property_scope(properties[0]);
  NodeGraphTag tag;
  tag.id = make_uuid_v7();
  tag.name = "Perspective Stabilize · " + std::string(doc.name_of(surface.tracker)) + " " + track->name;
  auto stabilize = make_node(K::surface_stabilize, {0, 0});
  set_graph_track(stabilize, surface);
  stabilize.name = track->name;
  stabilize.boolean_values[std::size_t(SurfaceStabilizePort::hold)] = true;
  stabilize.input_values[std::size_t(SurfaceStabilizePort::reference)] = reference;
  std::vector<PropertyGraphNode> nodes{stabilize};
  auto read = make_node(K::read_animated, {0, 520});
  read.scope = scope;
  configure_graph_properties(doc, owner, read);
  if (graph_property_port(read, properties[4]) == read.input_properties.size()) return std::nullopt;
  nodes.push_back(read);
  auto mode = make_node(K::string, {0, 760});
  mode.string_values[0] = std::string(corner_pin_enum_name(CornerPinCoordinateMode::destinations));
  nodes.push_back(mode);
  auto write = make_node(K::write_property, {720, 0});
  write.scope = scope;
  configure_graph_properties(doc, owner, write);
  for (std::size_t i = 0; i < properties.size(); ++i) {
    const auto port = graph_property_port(write, properties[i]);
    if (port == write.input_properties.size()) return std::nullopt;
    auto select = make_node(K::select, {400, double(i) * 140});
    connect(select, 0, stabilize, std::string(kTrackSampleValid));
    if (i < 4) connect(select, 1, stabilize, std::string(kSurfaceSampleCorners[i]));
    else connect(select, 1, mode);
    connect(select, 2, read, properties[i]);
    write.inputs.resize(std::max(write.inputs.size(), write.input_properties.size()));
    write.input_outputs.resize(write.inputs.size());
    connect(write, port, select);
    nodes.push_back(select);
  }
  nodes.push_back(write);
  tag.nodes = std::move(nodes);
  return tag;
}

std::optional<SurfaceStabilize> parse_surface_stabilize(const NodeGraphTag& tag) {
  const PropertyGraphNode *stabilize{}, *write{};
  for (const auto& node : tag.nodes) {
    if (node.kind == K::surface_stabilize) { if (stabilize) return std::nullopt; stabilize = &node; }
    else if (node.kind == K::write_property) { if (write) return std::nullopt; write = &node; }
  }
  if (!stabilize || !write || !write->scope.starts_with(kEffectPrefix)) return std::nullopt;
  const auto track = graph_track_of(*stabilize);
  const auto effect_text = std::string_view(write->scope).substr(kEffectPrefix.size(), write->scope.size() - kEffectPrefix.size() - 1);
  if (!track || !is_uuid_v7(effect_text)) return std::nullopt;
  return SurfaceStabilize{Uuid{effect_text}, stabilize->id, *track};
}

std::vector<std::pair<NodeGraphRef, SurfaceStabilize>> surface_stabilizes(const Document& doc, const Uuid& owner) {
  std::vector<std::pair<NodeGraphRef, SurfaceStabilize>> found;
  const auto* object = doc.object_of(owner);
  if (!object) return found;
  for (const auto& tag : object->node_graphs)
    if (const auto value = parse_surface_stabilize(tag)) found.push_back({NodeGraphRef{owner, tag.id}, *value});
  return found;
}

AnimationPropertyAddress surface_stabilize_address(const Uuid& owner, const Uuid& tag, const Uuid& node, SurfaceStabilizePort port) {
  const auto index = std::size_t(port);
  if (index <= std::size_t(SurfaceStabilizePort::auto_scale))
    return {owner, graph_parameter_property(tag, node, "boolean." + std::to_string(index))};
  return {owner, graph_input_property(tag, node, index)};
}
}  // namespace vecto::core
