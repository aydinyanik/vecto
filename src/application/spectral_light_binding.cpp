#include "spectral_light_binding.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_pose.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
ActionResult EffectCommands::bind_spectral_light_to_null(const EffectSelection& effect, const Uuid& light) {
  return SpectralLightBinding(editor_).bind(effect, light);
}
namespace {
const SpectralLight* find_light(const Document& doc, const EffectSelection& selection, const Uuid& light) {
  const auto* effects = doc.effects.effect_entries(selection.definition, selection.effect);
  if (!effects) return nullptr;
  const auto effect = std::ranges::find(*effects, selection.effect, &EffectEntry::id);
  if (effect == effects->end() || effect->type != EffectType::spectral_refraction) return nullptr;
  const auto at = std::ranges::find(effect->spectral_refraction.lights, light, &SpectralLight::id);
  return at == effect->spectral_refraction.lights.end() ? nullptr : &*at;
}
bool same_value(double a, double b, bool angle) {
  const double difference = angle ? std::remainder(a - b, 360.) : a - b;
  return std::abs(difference) <= 1e-8 * std::max({1., std::abs(a), std::abs(b)});
}
} // namespace

ActionResult SpectralLightBinding::bind(const EffectSelection& selection, const Uuid& light_id) {
  const auto& authored = editor_.session_.document;
  if (!find_light(authored, selection, light_id)) return {false, "The spectral light no longer exists"};
  if (editor_.view_selection()) return {false, "Bind the light on its source object"};
  const std::array fields{
      effect_animation_property(selection.effect, spectral_light_field(light_id, "x")),
      effect_animation_property(selection.effect, spectral_light_field(light_id, "y")),
      effect_animation_property(selection.effect, spectral_light_field(light_id, "direction"))};
  const auto host = graph_host_address(authored, {selection.definition, fields[0]}, editor_.inspected_selection().ordered);
  if (!host) return {false, "The spectral FX needs a scene owner"};
  const auto owner = host->owner;
  for (const auto& field : fields)
    if (!animation_component_editable(authored, {selection.definition, field}))
      return {false, "The spectral light is locked"};
  auto displayed = editor_.session.evaluated_document();
  const auto& graph_writes = editor_.node_graphs.graph_evaluation().writes;
  if (!graph_writes.empty()) apply_graph_writes(displayed, graph_writes, displayed.mutation_revision(), {});
  const auto* light = find_light(displayed, selection, light_id);
  const auto* board = displayed.owning_artboard(owner);
  if (!light || !board) return {false, "The displayed spectral light is unavailable"};
  const auto* group = displayed.find_group(owner);
  const bool world_space = group && group->filter_layer.has_value();
  const auto frame = world_space ? std::optional{AffineTransform{}} : displayed.world_matrix(owner);
  const auto parent_inverse = inverse(affine_from(board->transform));
  if (!frame || !inverse(*frame) || !parent_inverse) return {false, "The light's transform frame is singular"};
  const auto placement = compose(*parent_inverse, *frame);
  const auto point = transform_point(placement, {light->x, light->y});
  const double radians = light->direction * std::numbers::pi / 180.;
  const Point axis{placement.a * std::cos(radians) + placement.c * std::sin(radians),
                   placement.b * std::cos(radians) + placement.d * std::sin(radians)};
  if (!std::isfinite(axis.x) || !std::isfinite(axis.y) || std::hypot(axis.x, axis.y) <= 1e-12)
    return {false, "The light's direction frame is singular"};
  TransformIntent transform;
  transform.position = point;
  transform.rotation = std::atan2(axis.y, axis.x) * 180. / std::numbers::pi;
  auto candidate = authored;
  const auto* authored_board = candidate.find_artboard(board->id);
  if (!authored_board) return {false, "The light's artboard is unavailable"};
  const auto controller = candidate.create_group({board->id, std::nullopt, authored_board->children.size()},
      transform, "Spectral Light Controller");
  if (controller.empty()) return {false, "Cannot create the light controller on this artboard"};
  NodeGraphTag graph;
  graph.id = make_uuid_v7(); graph.name = "Bind Spectral Light to Null";
  PropertyGraphNode reader;
  reader.id = make_uuid_v7(); reader.kind = PropertyGraphNodeKind::read_result;
  reader.reference = {true, controller, {}}; reader.position = {40, 50};
  PropertyGraphNode writer;
  writer.id = make_uuid_v7(); writer.kind = PropertyGraphNodeKind::write_property;
  writer.scope = graph_property_scope(fields[0]); writer.position = {400, 50};
  configure_graph_properties(candidate, owner, writer);
  const auto properties = graph_properties(candidate, owner);
  for (std::size_t i = 0; i < fields.size(); ++i) {
    const auto port = graph_property_port(writer, fields[i]);
    if (!graph_socket_property(properties, fields[i])) return {false, "The light component has no graph write socket"};
    // Position is normally exposed as Vec2D. As with Link Property, retain the
    // scalar component socket when wiring separate coordinate-correct readings.
    if (port == writer.input_properties.size()) writer.input_properties.push_back(fields[i]);
    writer.inputs.resize(std::max(writer.inputs.size(), writer.input_properties.size()));
    writer.input_outputs.resize(writer.inputs.size());
    writer.inputs[port] = reader.id;
    writer.input_outputs[port] = std::string((world_space ? kGraphWorldPose : kGraphOwnerLocalPose)[i]);
  }
  graph.nodes = {reader, writer};
  auto graphs = candidate.object_of(owner)->node_graphs;
  graphs.push_back(graph);
  if (!candidate.replace_node_graphs(owner, std::move(graphs)) || !candidate.finite())
    return {false, "Cannot attach the light controller graph to this owner"};
  auto sampled = candidate;
  apply_animation_samples(sampled, sample_animation_frame(candidate, editor_.timeline_.current_frame), candidate.mutation_revision(), {});
  const auto result = evaluate_node_graphs(sampled, editor_.timeline_.current_frame, &candidate);
  for (const auto& diagnostic : result.diagnostics)
    if (diagnostic.graph.tag == graph.id) return {false, diagnostic.message};
  const std::array expected{light->x, light->y, light->direction};
  for (std::size_t i = 0; i < fields.size(); ++i) {
    const auto write = std::ranges::find_if(result.writes, [&](const auto& value) {
      return value.owner == selection.definition && value.property == fields[i];
    });
    const auto* value = write == result.writes.end() ? nullptr : std::get_if<double>(&write->value);
    if (!value || !same_value(*value, expected[i], i == 2))
      return {false, "The controller graph cannot preserve the displayed light pose"};
  }
  return editor_.structural_action("Bind Spectral Light to Null", [&] {
    editor_.session_.document = std::move(candidate);
    editor_.session_.selection = {{controller}, controller, controller};
    editor_.session_.selected_effect.reset();
    return true;
  });
}
} // namespace vecto::core
