#include "vecto/core/surface_pin.hpp"

#include "vecto/core/corner_pin.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/tracking_surface.hpp"

#include <algorithm>
#include <cmath>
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
constexpr std::string_view kEffectPrefix = "effect.";
}  // namespace

std::array<std::string, 15> surface_pin_properties(const Uuid& effect) {
  return {effect_animation_property(effect, "corner_pin.top_left"), effect_animation_property(effect, "corner_pin.top_right"),
          effect_animation_property(effect, "corner_pin.bottom_right"), effect_animation_property(effect, "corner_pin.bottom_left"),
          effect_animation_property(effect, kCornerPinCoordinateMode), effect_animation_property(effect, "corner_pin.lens_center"),
          effect_animation_property(effect, "corner_pin.lens_focal"), effect_animation_property(effect, "corner_pin.lens_k1"),
          effect_animation_property(effect, "corner_pin.lens_k2"), effect_animation_property(effect, "corner_pin.lens_aspect"),
          effect_animation_property(effect, "corner_pin.lens_skew"), effect_animation_property(effect, kCornerPinLensModel),
          effect_animation_property(effect, "corner_pin.lens_k3"), effect_animation_property(effect, "corner_pin.lens_p1"),
          effect_animation_property(effect, "corner_pin.lens_p2")};
}

std::optional<NodeGraphTag> make_surface_pin(const Document& doc, const Uuid& owner, const Uuid& effect, const TrackRef& surface,
                                             const std::array<Point, 4>& uv, TrackSampleSpace space) {
  const auto* tracker = doc.motion_tracking.find(surface.tracker);
  const auto* track = tracker ? tracker->points.find(surface.track) : nullptr;
  if (!track || !track->surface) return std::nullopt;
  const auto properties = surface_pin_properties(effect);
  const auto scope = graph_property_scope(properties[0]);
  NodeGraphTag tag;
  tag.id = make_uuid_v7();
  tag.name = "Surface Pin · " + std::string(doc.name_of(surface.tracker)) + " " + track->name;
  auto sample = make_node(surface_sample_kind(space), {360, 0});
  set_graph_track(sample, surface);
  sample.name = track->name;
  // Hold on: a lost frame keeps the last valid corners (a snapped pin's incoming tuple is the
  // artwork's pre-pin rest, which would flash off the surface). An ordinary Step parameter.
  sample.boolean_values[0] = true;
  std::vector<PropertyGraphNode> nodes;
  for (std::size_t i = 0; i < 4; ++i) {
    auto placement = make_node(K::vector2, {0, double(i) * 120});
    placement.input_values[0] = uv[i].x; placement.input_values[1] = uv[i].y;
    connect(sample, i + 1, placement);
    nodes.push_back(placement);
  }
  nodes.push_back(sample);
  // The pin's incoming values: the writer below this tag, or the Corner Pin's own animation.
  auto read = make_node(K::read_animated, {360, 520});
  read.scope = scope;
  configure_graph_properties(doc, owner, read);
  if (graph_property_port(read, properties[4]) == read.input_properties.size()) return std::nullopt;
  nodes.push_back(read);
  auto mode = make_node(K::string, {360, 760});
  mode.string_values[0] = std::string(corner_pin_enum_name(CornerPinCoordinateMode::destinations));
  nodes.push_back(mode);
  auto write = make_node(K::write_property, {1000, 0});
  write.scope = scope;
  configure_graph_properties(doc, owner, write);
  // The corners, the mode and the tracker's lens (interior points follow calibrated footage).
  constexpr std::array<std::string_view, 10> lens{kSurfaceSampleLensCenter, kSurfaceSampleLensFocal, kSurfaceSampleLensK1, kSurfaceSampleLensK2,
      kSurfaceSampleLensAspect, kSurfaceSampleLensSkew, kSurfaceSampleLensModel, kSurfaceSampleLensK3, kSurfaceSampleLensP1, kSurfaceSampleLensP2};
  for (std::size_t i = 0; i < properties.size(); ++i) {
    const auto port = graph_property_port(write, properties[i]);
    if (port == write.input_properties.size()) return std::nullopt;
    auto select = make_node(K::select, {720, double(i) * 140});
    connect(select, 0, sample, std::string(kTrackSampleValid));
    if (i < 4) connect(select, 1, sample, std::string(kSurfaceSampleCorners[i]));
    else if (i == 4) connect(select, 1, mode);
    else connect(select, 1, sample, std::string(lens[i - 5]));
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

std::array<std::string, 5> surface_pin_envelope_properties() {
  return {"envelope.top_left", "envelope.top_right", "envelope.bottom_right", "envelope.bottom_left", std::string(kEnvelopeCoordinateMode)};
}

std::optional<NodeGraphTag> make_surface_pin_envelope(const Document& doc, const Uuid& owner, const TrackRef& surface,
                                                      const std::array<Point, 4>& uv) {
  const auto* bend = doc.find_bend(owner);
  const auto* tracker = doc.motion_tracking.find(surface.tracker);
  const auto* track = tracker ? tracker->points.find(surface.track) : nullptr;
  if (!bend || bend->kind != DeformerKind::envelope || !track || !track->surface) return std::nullopt;
  const auto properties = surface_pin_envelope_properties();
  NodeGraphTag tag;
  tag.id = make_uuid_v7();
  tag.name = "Surface Pin \u00b7 " + std::string(doc.name_of(surface.tracker)) + " " + track->name;
  auto sample = make_node(surface_sample_kind(TrackSampleSpace::destination_local), {360, 0});
  set_graph_track(sample, surface);
  sample.name = track->name;
  sample.boolean_values[0] = true;  // Hold, as for a Corner Pin's pin
  std::vector<PropertyGraphNode> nodes;
  for (std::size_t i = 0; i < 4; ++i) {
    auto placement = make_node(K::vector2, {0, double(i) * 120});
    placement.input_values[0] = uv[i].x; placement.input_values[1] = uv[i].y;
    connect(sample, i + 1, placement);
    nodes.push_back(placement);
  }
  nodes.push_back(sample);
  // The Envelope's incoming values (a lower writer or its own animation), passed on an ordinary loss.
  auto read = make_node(K::read_animated, {360, 520});
  configure_graph_properties(doc, owner, read);
  if (graph_property_port(read, properties[4]) == read.input_properties.size()) return std::nullopt;
  nodes.push_back(read);
  auto mode = make_node(K::string, {360, 760});
  mode.string_values[0] = std::string(envelope_coordinate_mode_name(EnvelopeCoordinateMode::destinations));
  nodes.push_back(mode);
  auto write = make_node(K::write_property, {1000, 0});
  configure_graph_properties(doc, owner, write);
  for (std::size_t i = 0; i < properties.size(); ++i) {
    const auto port = graph_property_port(write, properties[i]);
    if (port == write.input_properties.size()) return std::nullopt;
    auto select = make_node(K::select, {720, double(i) * 140});
    connect(select, 0, sample, std::string(kTrackSampleValid));
    if (i < 4) connect(select, 1, sample, std::string(kSurfaceSampleCorners[i]));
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

std::optional<SurfacePin> parse_surface_pin(const NodeGraphTag& tag) {
  const PropertyGraphNode *sample{}, *write{};
  for (const auto& node : tag.nodes) {
    if (graph_is_surface_sample(node.kind)) { if (sample) return std::nullopt; sample = &node; }
    else if (node.kind == K::write_property) { if (write) return std::nullopt; write = &node; }
  }
  if (!sample || !write) return std::nullopt;
  const auto track = graph_track_of(*sample);
  if (!track) return std::nullopt;
  SurfacePin pin;
  pin.sample = sample->id;
  pin.surface = *track;
  std::vector<std::string> properties;
  if (write->scope.empty()) {
    // An Envelope pin: the Write of the Envelope's corners and mode.
    if (graph_property_port(*write, kEnvelopeCoordinateMode) == write->input_properties.size()) return std::nullopt;
    pin.envelope = true;
    for (auto& property : surface_pin_envelope_properties()) properties.push_back(std::move(property));
  } else {
    if (!write->scope.starts_with(kEffectPrefix)) return std::nullopt;
    const auto effect_text = std::string_view(write->scope).substr(kEffectPrefix.size(), write->scope.size() - kEffectPrefix.size() - 1);
    if (!is_uuid_v7(effect_text)) return std::nullopt;
    pin.effect = Uuid{effect_text};
    for (auto& property : surface_pin_properties(pin.effect)) properties.push_back(std::move(property));
  }
  // Every corner, the mode (and a Corner Pin's lens) are written through a Select fed by this sample.
  for (const auto& property : properties) {
    const auto port = graph_property_port(*write, property);
    const auto* select = port < write->input_properties.size() ? input_node(tag, *write, port) : nullptr;
    const auto* valid = select && select->kind == K::select ? input_node(tag, *select, 0) : nullptr;
    if (!valid || valid->id != sample->id) return std::nullopt;
  }
  for (std::size_t i = 0; i < 4; ++i) {
    const auto* placement = input_node(tag, *sample, i + 1);
    if (!placement || placement->kind != K::vector2) return std::nullopt;
    pin.placements[i] = placement->id;
  }
  return pin;
}

std::vector<std::pair<NodeGraphRef, SurfacePin>> surface_pins(const Document& doc, const Uuid& owner) {
  std::vector<std::pair<NodeGraphRef, SurfacePin>> pins;
  const auto* object = doc.object_of(owner);
  if (!object) return pins;
  for (const auto& tag : object->node_graphs)
    if (const auto pin = parse_surface_pin(tag)) pins.push_back({NodeGraphRef{owner, tag.id}, *pin});
  return pins;
}

std::vector<AnimationPropertyAddress> surface_pin_placement_addresses(const Uuid& owner, const Uuid& tag, const SurfacePin& pin) {
  std::vector<AnimationPropertyAddress> addresses;
  for (const auto& node : pin.placements)
    for (std::size_t port = 0; port < 2; ++port) addresses.push_back({owner, graph_input_property(tag, node, port)});
  return addresses;
}

AnimationPropertyAddress surface_pin_hold_address(const Uuid& owner, const Uuid& tag, const SurfacePin& pin) {
  return {owner, graph_parameter_property(tag, pin.sample, "boolean.0")};
}

std::optional<Point> surface_pin_placement_for(const std::array<Point, 4>& uv, const std::array<Point, 4>& placed,
                                              Point point, const TrackingLens& lens) noexcept {
  // The frame's surface map S takes uv[i] to placed[i]: S = P o U^-1 for the unit-square maps U
  // (onto the placements) and P (onto the placed corners), so S^-1(point) = U(P^-1(point)).
  const auto unit = surface_uv(placed, point, lens);
  const auto placements = surface_homography(uv);
  const auto mapped = unit && placements ? placements->map(*unit) : std::nullopt;
  if (!mapped || !std::isfinite(mapped->x) || !std::isfinite(mapped->y)) return std::nullopt;
  return mapped;
}

std::optional<std::array<Point, 4>> surface_pin_placements(const NodeGraphTag& tag, const SurfacePin& pin) {
  std::array<Point, 4> uv{};
  for (std::size_t i = 0; i < 4; ++i) {
    const auto* node = graph_node(tag, pin.placements[i]);
    if (!node) return std::nullopt;
    uv[i] = {node->input_values[0], node->input_values[1]};
  }
  return uv;
}
}  // namespace vecto::core
