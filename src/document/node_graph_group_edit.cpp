#include "vecto/core/node_graph_group_edit.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/noise_animation.hpp"
#include <algorithm>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
using T = GraphSocketType;
void connect(PropertyGraphNode& node, std::size_t port, std::optional<Uuid> id, std::string socket = {}) {
  node.inputs.resize(std::max(node.inputs.size(), port + 1)); node.input_outputs.resize(node.inputs.size());
  node.inputs[port] = std::move(id); node.input_outputs[port] = std::move(socket);
}
bool tracks_into(Document& doc, const std::vector<AnimationTrack>& tracks) {
  for (const auto& track : tracks) if (!doc.paste_animation_track(track, {track.owner, track.property})) return false;
  return true;
}
T animation_socket(const AnimationValue& value) { return std::array{T::number, T::integer, T::boolean, T::string, T::color}[value.index()]; }
}
GraphSocketDefinition graph_output_socket(const Document& doc, const Uuid& owner, const PropertyGraphNode& node, std::string_view socket, const NodeGraphTag* scope) {
  if (scope && node.kind == K::select) {
    const auto* source = &node; std::string output(socket);
    for (std::size_t i = 0; i < scope->nodes.size() && source->kind == K::select; ++i) {
      const auto input = graph_input(*source, 1); if (!input) break;
      output = graph_input_output(*source, 1); source = graph_node(*scope, *input); if (!source) break;
    }
    if (source && source->kind != K::select) return graph_output_socket(doc, owner, *source, output);
  }
  for (const auto& spec : graph_group_sockets(doc, node, true)) if (spec.id.text() == socket || node.kind == K::group_value) return spec;
  if (node.kind == K::geometry_output) {
    auto spec = make_graph_socket(T::enumeration, "Geometry Output"); spec.initial = std::string(geometry_output_name(node.enum_value)); spec.choices = "curves|points-only"; return spec;
  }
  T type = T::number; std::string name(graph_node_type(node.kind)->label);
  // An image node's output is an image: a Rasterize node inside a group gives it an Image output.
  if (graph_image_node(node.kind)) return make_graph_socket(T::image, node.name.empty() ? name : node.name);
  if (graph_has_target(node.kind)) {
    auto props = graph_query_outputs(node.kind);
    if (graph_has_reference(node.kind)) if (const auto target = resolve_graph_reference(doc, owner, node.reference)) props = graph_read_properties(doc, *target);
    if (const auto at = std::ranges::find(props, socket, &GraphWriteProperty::id); at != props.end()) {
      name = at->label;
      if (!at->second.empty()) type = T::vector2;
      else if (at->type == AnimationValueType::integer) type = T::integer;
      else if (at->type == AnimationValueType::boolean) type = T::boolean;
      else if (at->type == AnimationValueType::color) type = T::color;
      else if (at->type == AnimationValueType::text) type = T::string;
    }
    if (socket == kGraphGeometry) type = T::geometry;
    if (socket == kGraphField) type = T::field;
  } else if (graph_is_particle(node.kind)) {
    const auto output = graph_particle_output_type(node);
    type = output == "Prototypes" ? T::prototypes : output == "Particles" ? T::particles :
        output == "Vector3" ? T::vector3 : output == "Integer" ? T::integer : T::number;
  } else if (node.kind == K::field) type = T::field;
  else if (graph_is_native(node.kind) || graph_geometry_input_count(node.kind)) type = T::geometry;
  else if (node.kind == K::primitive || node.kind == K::set_point_position) type = T::geometry;
  else if (node.kind == K::vector2 || (graph_is_vector_math(node.kind) && !graph_vector_scalar_output(node.kind))) type = T::vector2;
  else if (node.kind == K::vector3) type = T::vector3;
  else if (node.kind == K::integer || node.kind == K::to_integer || node.kind == K::string_length) type = T::integer;
  else if (node.kind == K::boolean || node.kind == K::logical_and || node.kind == K::logical_or || node.kind == K::logical_not || node.kind == K::equal || node.kind == K::less || node.kind == K::greater || node.kind == K::to_boolean) type = T::boolean;
  else if (node.kind == K::color) type = T::color;
  else if (node.kind == K::string || graph_string_parameter(node.kind, 0) || node.kind == K::to_string || node.kind == K::geometry_output) type = T::string;
  return make_graph_socket(type, name);
}
GraphSocketDefinition graph_input_socket(const Document& doc, const Uuid& owner, const PropertyGraphNode& node, std::size_t port) {
  const auto group = graph_group_sockets(doc, node, false);
  if (port < group.size()) return group[port];
  auto spec = make_graph_socket(T::number, "Input " + std::to_string(port + 1));
  if (node.kind == K::noise && port >= 4) {
    const auto value = graph_noise_input_value(node, port); spec.name = std::string(graph_noise_input_field(port));
    std::visit([&](const auto& v) {
      if constexpr (std::is_same_v<std::decay_t<decltype(v)>, Point>) { spec.type = T::vector2; spec.initial = v.x; spec.initial_y = v.y; }
      else if constexpr (std::is_constructible_v<AnimationValue, decltype(v)>) { spec.initial = v; spec.type = animation_socket(spec.initial); }
    }, value);
    visit_noise_animation_field(node.noise, spec.name, [&](const auto& member, double low, double high) {
      spec.minimum = low; spec.maximum = high;
      using Value = std::remove_cvref_t<decltype(member)>;
      if constexpr (std::is_enum_v<Value>) {
        spec.type = T::enumeration;
        for (int i = int(low); i <= int(high); ++i) {
          if (!spec.choices.empty()) spec.choices += '|';
          spec.choices += noise_animation_enum_name(static_cast<Value>(i));
        }
      }
      return true;
    });
    return spec;
  }
  if (graph_is_native(node.kind)) {
    const auto schema = graph_native_type(node); const auto index = port - graph_native_input_count(node);
    if (schema && index < schema->properties.size()) {
      const auto& property = schema->properties[index]; spec = make_graph_socket(animation_socket(property.initial), property.label);
      spec.initial = node.native_values[index]; spec.minimum = property.minimum; spec.maximum = property.maximum; spec.choices = property.choices;
      if (!spec.choices.empty() && std::holds_alternative<std::string>(spec.initial)) spec.type = T::enumeration;
      return spec;
    }
  }
  if (const auto* socket = graph_set_appearance_socket(node.kind, port)) {
    // Exposed on a group, a value socket always carries a value: the group input's.
    const bool color = socket->type == "Color";
    spec = make_graph_socket(port == kGraphSetAppearanceSelectionPort ? T::boolean : color ? T::color : T::number,
        std::string(socket->label));
    if (port == kGraphSetAppearanceSelectionPort) spec.initial = true;
    if (port == kGraphSetAppearanceFillOpacityPort) {
      spec.initial = 1.0;
      spec.minimum = 0.0;
      spec.maximum = 1.0;
    }
    if (port == kGraphSetAppearanceStrokeWidthPort) {
      spec.initial = AppearanceEntry{}.stroke_width;
      spec.minimum = 0.0;
      spec.maximum = 100000.0;
    }
    return spec;
  }
  if (graph_is_particle(node.kind) && port < graph_native_input_count(node.kind)) {
    const auto type = graph_particle_input_type(node, port);
    return make_graph_socket(type == "Geometry" ? T::geometry : type == "Vector3" ? T::vector3 :
        type == "Particles" ? T::particles : T::prototypes, std::string(graph_particle_input_label(node.kind, port)));
  }
  if (node.kind == K::output_particles) return make_graph_socket(T::particles, "Particles");
  if (node.kind == K::vector3_x || node.kind == K::vector3_y || node.kind == K::vector3_z) return make_graph_socket(T::vector3, "Vector3");
  if (port < graph_geometry_input_count(node) || node.kind == K::output_geometry)
    return make_graph_socket(T::geometry, node.kind == K::modifier ? graph_modifier_input_label(node, port) : "Geometry");
  if ((node.kind == K::field && port == 0) || (node.kind == K::sample_field && port == 5)) return make_graph_socket(T::field, "Field");
  if (node.kind == K::write_property && port < node.input_properties.size()) {
    auto read = node; read.kind = K::read_result; return graph_output_socket(doc, owner, read, node.input_properties[port]);
  }
  if (node.kind == K::vector_x || node.kind == K::vector_y) return make_graph_socket(T::vector2, "Vector");
  if (node.kind == K::color_red || node.kind == K::color_green || node.kind == K::color_blue || node.kind == K::color_alpha)
    return make_graph_socket(T::color, "Color");
  if (node.kind == K::to_number) return make_graph_socket(T::integer, "Integer");
  if (graph_boolean_input(node.kind, port)) { spec.type = T::boolean; spec.initial = node.boolean_values[port]; }
  else if (graph_string_input(node.kind, port)) { spec.type = T::string; spec.initial = node.string_values[port]; }
  else if (graph_vector_input(node.kind, port)) { spec.type = T::vector2; spec.initial = node.vector_values[port].x; spec.initial_y = node.vector_values[port].y; }
  else if (port < node.input_values.size()) spec.initial = node.input_values[port];
  return spec;
}
bool group_graph_nodes(Document& doc, const NodeGraphRef& context, std::span<const Uuid> selection, std::string name, Uuid& placement) {
  const auto ref = graph_authored_ref(doc, context);
  const auto* original = node_graph(doc, ref); if (!original || selection.empty()) return false;
  auto parent = *original;
  std::unordered_set<std::string> chosen;
  for (const auto& id : graph_loop_selection(parent, selection)) if (const auto* node = graph_node(parent, id); node && node->kind != K::group_input && node->kind != K::group_output) chosen.insert(id.text());
  // Linked settings are one authored unit. Include its placements together so grouping never severs a link.
  bool grew = true;
  while (grew) { grew = false;
    for (const auto& node : parent.nodes) if (!node.settings_source.empty() && (chosen.contains(node.id.text()) || chosen.contains(node.settings_source.text()))) {
      grew |= chosen.insert(node.id.text()).second; grew |= chosen.insert(node.settings_source.text()).second;
    }
  }
  if (chosen.empty()) return false;
  // A reusable group holds neither FX nodes with their members nor Field layers: refuse them
  // before anything moves instead of dropping their settings and keys. Set Appearance and
  // Rasterize nodes go in: their fills and strokes become the definition's, shared by every
  // placement.
  const auto members = graph_effects(parent);
  std::vector<EffectEntry> moved_members;
  for (const auto& node : parent.nodes) {
    if (!chosen.contains(node.id.text())) continue;
    if ((graph_image_node(node.kind) && !graph_group_member_node(node.kind)) || !node.field_layers.get().empty()) return false;
    const auto member = std::ranges::find(members, node.id, &EffectEntry::id);
    if (member == members.end()) continue;
    if (!graph_group_member_node(node.kind)) return false;
    moved_members.push_back(*member);
  }
  NodeGraphTag group; group.id = make_uuid_v7(); group.name = name.empty() ? "Node Group" : std::move(name);
  if (!moved_members.empty()) {
    for (auto& member : moved_members) member.group = group.id;
    group.effects.write() = moved_members;
  }
  PropertyGraphNode in, out, call;
  in.id = make_uuid_v7(); in.kind = K::group_input; in.group_definition = group.id;
  out.id = make_uuid_v7(); out.kind = K::group_output; out.group_definition = group.id;
  call.id = make_uuid_v7(); call.kind = K::group; call.group_definition = group.id;
  std::unordered_map<std::string, std::size_t> inputs, outputs;
  Point center{}; double right{};
  for (const auto& node : parent.nodes) if (chosen.contains(node.id.text())) { group.nodes.push_back(node); center.x += node.position.x; center.y += node.position.y; right = std::max(right, node.position.x); }
  center.x /= group.nodes.size(); center.y /= group.nodes.size(); call.position = center;
  for (auto& node : group.nodes) for (std::size_t p = 0; p < node.inputs.size(); ++p) if (node.inputs[p] && !chosen.contains(node.inputs[p]->text())) {
    const auto source = *node.inputs[p]; const std::string socket(graph_input_output(node, p));
    const auto key = source.text() + ':' + socket;
    const auto [at, added] = inputs.emplace(key, inputs.size());
    if (added) {
      auto spec = graph_output_socket(doc, context.owner, *graph_node(parent, source), socket, original); spec.id = make_uuid_v7();
      group.group_inputs.push_back(spec); call.input_properties.push_back(spec.id.text()); connect(call, at->second, source, socket);
    }
    connect(node, p, in.id, group.group_inputs[at->second].id.text());
  }
  for (auto& node : parent.nodes) if (!chosen.contains(node.id.text())) for (std::size_t p = 0; p < node.inputs.size(); ++p) if (node.inputs[p] && chosen.contains(node.inputs[p]->text())) {
    const auto source = *node.inputs[p]; const std::string socket(graph_input_output(node, p)); const auto key = source.text() + ':' + socket;
    const auto [at, added] = outputs.emplace(key, outputs.size());
    if (added) {
      auto spec = graph_output_socket(doc, context.owner, *graph_node(*original, source), socket, original); spec.id = make_uuid_v7();
      group.group_outputs.push_back(spec); out.input_properties.push_back(spec.id.text()); connect(out, at->second, source, socket);
    }
    connect(node, p, call.id, group.group_outputs[at->second].id.text());
  }
  // A terminal selection remains reusable even when it has no outgoing wires yet.
  if (group.group_outputs.empty()) for (const auto& node : group.nodes) if (graph_node_type(node.kind)->has_output && !graph_named_outputs(node.kind)) {
    auto spec = graph_output_socket(doc, context.owner, node, {}, original); group.group_outputs.push_back(spec);
    out.input_properties.push_back(spec.id.text()); connect(out, group.group_outputs.size() - 1, node.id);
  }
  in.position = {center.x - 300, center.y}; out.position = {right + 300, center.y};
  group.nodes.push_back(in); group.nodes.push_back(out);
  std::vector<AnimationTrack> tracks;
  for (const auto& node : group.nodes) for (const auto& track : doc.base_animation_tracks()) {
    const auto from = graph_parameter_property(parent.id, node.id, "");
    if (track.owner == ref.owner && track.property.starts_with(from)) {
      auto moved = track; moved.owner = group.id; moved.property.replace(0, from.size(), graph_parameter_property(group.id, node.id, "")); tracks.push_back(std::move(moved));
    }
  }
  // The moved members' own keys (their fills, strokes and settings) follow them to the definition.
  for (const auto& member : moved_members) {
    std::vector<std::string> prefixes{"effect." + member.id.text() + '.'};
    for (const auto& entry : member.rasterize_appearance) prefixes.push_back("appearance.entry." + entry.id.text() + '.');
    for (const auto& track : doc.base_animation_tracks()) {
      if (track.owner != ref.owner) continue;
      if (std::ranges::none_of(prefixes, [&](const std::string& prefix) { return track.property.starts_with(prefix); })) continue;
      auto moved = track;
      moved.owner = group.id;
      tracks.push_back(std::move(moved));
    }
  }
  std::erase_if(parent.nodes, [&](const auto& node) { return chosen.contains(node.id.text()); }); parent.nodes.push_back(call);
  auto groups = doc.node_groups(); groups.push_back(group);
  if (!doc.replace_node_groups(std::move(groups)) || !doc.replace_graph(ref, std::move(parent)) || !tracks_into(doc, tracks)) return false;
  placement = call.id; return true;
}
bool make_graph_group_unique(Document& doc, const NodeGraphRef& context, const Uuid& id) {
  const auto ref = graph_authored_ref(doc, context); const auto* graph = node_graph(doc, ref);
  const auto* node = graph ? graph_node_settings(*graph, id) : nullptr;
  const auto* definition = node ? doc.find_node_group(node->group_definition) : nullptr;
  if (!definition) return false;
  auto copy = *definition; std::vector<AnimationTrack> tracks;
  for (const auto& track : doc.base_animation_tracks()) if (track.owner == definition->id) tracks.push_back(track);
  renew_graph_identities(copy, tracks, {}, true);
  for (auto& track : tracks) track.owner = copy.id;
  for (auto& entry : copy.nodes) if (entry.kind == K::group_input || entry.kind == K::group_output) entry.group_definition = copy.id;
  // Socket IDs are local to a definition and remain stable for this placement's values and tracks.
  auto parent = *graph; auto& call = *std::ranges::find(parent.nodes, id, &PropertyGraphNode::id); call.group_definition = copy.id;
  auto groups = doc.node_groups(); groups.push_back(std::move(copy));
  return doc.replace_node_groups(std::move(groups)) && doc.replace_graph(ref, std::move(parent)) && tracks_into(doc, tracks);
}
bool ungroup_graph_nodes(Document& doc, const NodeGraphRef& context, std::span<const Uuid> ids, std::vector<Uuid>& selected) {
  const auto ref = graph_authored_ref(doc, context);
  for (const auto& id : ids) {
    const auto* source = node_graph(doc, ref); const auto* settings = source ? graph_node_settings(*source, id) : nullptr;
    const auto* definition = settings ? doc.find_node_group(settings->group_definition) : nullptr;
    if (!definition || settings->kind != K::group) continue;
    // Materialize the placement's authored defaults/tracks before removing it.
    auto call = *settings; const auto* placed = graph_node(*source, id); call.inputs = placed->inputs; call.input_outputs = placed->input_outputs;
    auto parent = *source; auto body = *definition; std::vector<AnimationTrack> tracks;
    if (settings->id == id) {
      // Keep the surviving linked placements linked to one authored source.
      const auto remaining = std::ranges::find_if(parent.nodes, [&](const auto& node) {
        return node.id != id && !node.settings_source.empty() && graph_node_settings(*source, node.id) == settings;
      });
      if (remaining != parent.nodes.end()) {
        const auto next = remaining->id;
        const auto resolved = resolved_graph_settings(*source);
        *remaining = *graph_node(resolved, next); remaining->settings_source = {};
        for (auto& node : parent.nodes) if (node.id != next && node.id != id && !node.settings_source.empty() && graph_node_settings(*source, node.id) == settings)
          node.settings_source = next;
        const auto prefix = graph_parameter_property(parent.id, id, "");
        for (const auto& track : doc.base_animation_tracks()) if (track.owner == ref.owner && track.property.starts_with(prefix)) {
          auto copy = track; copy.property.replace(0, prefix.size(), graph_parameter_property(parent.id, next, "")); tracks.push_back(std::move(copy));
        }
      }
    }
    for (const auto& track : doc.base_animation_tracks()) if (track.owner == definition->id) tracks.push_back(track);
    renew_graph_identities(body, tracks, ref.owner, false);
    for (auto& track : tracks) { const auto at = track.property.find(definition->id.text()); if (at != std::string::npos) track.property.replace(at, definition->id.text().size(), parent.id.text()); }
    std::unordered_map<std::string, Uuid> defaults;
    for (std::size_t p = 0; p < definition->group_inputs.size(); ++p) {
      const auto& spec = definition->group_inputs[p]; PropertyGraphNode value; value.id = make_uuid_v7(); value.kind = K::group_value;
      value.name = spec.name; value.integer = static_cast<std::int64_t>(spec.type); value.value_socket = spec; value.group_values = {{spec.id, spec.initial, spec.initial_y, spec.initial_z}};
      if (const auto at = std::ranges::find(call.group_values, spec.id, &GraphSocketValue::socket); at != call.group_values.end()) value.group_values[0] = *at;
      connect(value, 0, graph_input(call, p), std::string(graph_input_output(call, p))); value.position = {placed->position.x - 260, placed->position.y + p * 100.};
      const auto from = graph_parameter_property(parent.id, settings->id, "socket." + spec.id.text());
      for (const auto& track : doc.base_animation_tracks()) if (track.owner == ref.owner && track.property.starts_with(from)) {
        auto copy = track; copy.property.replace(0, from.size(), graph_parameter_property(parent.id, value.id, "socket." + spec.id.text())); tracks.push_back(std::move(copy));
      }
      defaults.emplace(spec.id.text(), value.id); parent.nodes.push_back(std::move(value));
    }
    std::unordered_set<std::string> interface_ids;
    for (const auto& node : body.nodes) if (node.kind == K::group_input) interface_ids.insert(node.id.text());
    for (auto& node : body.nodes) for (std::size_t p = 0; p < node.inputs.size(); ++p) if (node.inputs[p] && interface_ids.contains(node.inputs[p]->text())) {
      const auto at = defaults.find(std::string(graph_input_output(node, p))); if (at == defaults.end()) return false;
      connect(node, p, at->second);
    }
    const auto output = std::ranges::find(body.nodes, K::group_output, &PropertyGraphNode::kind);
    // What a wire that read a group output reads now: the Typed Value node made for it, or for
    // an Image output the image node inside directly (an image passes through no value node).
    struct Rewired { std::optional<Uuid> node; std::string socket; };
    std::unordered_map<std::string, Rewired> outputs;
    for (std::size_t p = 0; p < definition->group_outputs.size(); ++p) {
      const auto& spec = definition->group_outputs[p];
      if (spec.type == T::image) {
        Rewired direct;
        if (output != body.nodes.end()) { direct.node = graph_input(*output, p); direct.socket = std::string(graph_input_output(*output, p)); }
        outputs.emplace(spec.id.text(), std::move(direct));
        continue;
      }
      PropertyGraphNode value; value.id = make_uuid_v7(); value.kind = K::group_value;
      value.name = spec.name; value.integer = static_cast<std::int64_t>(spec.type); value.value_socket = spec; value.group_values = {{spec.id, spec.initial, spec.initial_y, spec.initial_z}};
      if (output != body.nodes.end()) {
        connect(value, 0, graph_input(*output, p), std::string(graph_input_output(*output, p)));
        if (p < output->group_values.size()) value.group_values[0] = output->group_values[p];
        const auto prefix = graph_parameter_property(parent.id, output->id, "socket." + spec.id.text());
        for (auto& track : tracks) if (track.property.starts_with(prefix)) track.property.replace(0, prefix.size(), graph_parameter_property(parent.id, value.id, "socket." + spec.id.text()));
      }
      value.position = {placed->position.x + 260, placed->position.y + p * 100.}; outputs.emplace(spec.id.text(), Rewired{value.id, {}}); parent.nodes.push_back(std::move(value));
      selected.push_back(parent.nodes.back().id);
    }
    for (auto& node : parent.nodes) for (std::size_t p = 0; p < node.inputs.size(); ++p) if (node.inputs[p] == id) {
      const auto at = outputs.find(std::string(graph_input_output(node, p))); if (at == outputs.end()) return false; connect(node, p, at->second.node, at->second.socket);
    }
    std::erase_if(parent.nodes, [&](const auto& node) { return node.id == id; });
    // The members of the nodes inside the group (a Set Appearance node's fills and strokes)
    // become this graph's own copies, with the fresh ids given above.
    merge_graph_effects(parent, body);
    for (auto& node : body.nodes) if (node.kind != K::group_input && node.kind != K::group_output) { selected.push_back(node.id); parent.nodes.push_back(std::move(node)); }
    if (!doc.replace_graph(ref, std::move(parent)) || !tracks_into(doc, tracks)) return false;
  }
  return !selected.empty();
}
bool expose_graph_input(Document& doc, const NodeGraphRef& context, const Uuid& id, std::size_t port) {
  const auto ref = graph_authored_ref(doc, context); const auto* definition = doc.find_node_group(ref.tag);
  const auto* node = definition ? graph_node(*definition, id) : nullptr;
  if (!node || port >= graph_input_count(*node) || !graph_input_active(node->kind, port)) return false;
  const auto* settings = graph_node_settings(*definition, id); if (!settings) return false;
  auto group = *definition; auto spec = graph_input_socket(doc, context.owner, *settings, port); spec.id = make_uuid_v7();
  std::string field = "input." + std::to_string(port);
  if (graph_is_group(settings->kind) || settings->kind == K::group_value) {
    const auto sockets = graph_group_sockets(doc, *settings, false); field = "socket." + sockets[port].id.text();
  } else if (graph_is_native(settings->kind)) {
    const auto schema = graph_native_type(*settings); const auto index = port - graph_native_input_count(*settings);
    if (schema && index < schema->properties.size()) field = schema->properties[index].id;
  } else if (settings->kind == K::noise && port >= 4) field = "noise." + std::string(graph_noise_input_field(port));
  else if (graph_boolean_input(settings->kind, port)) field = "boolean." + std::to_string(port);
  else if (graph_string_input(settings->kind, port)) field = "string." + std::to_string(port);
  else if (graph_vector_input(settings->kind, port)) field = "vector." + std::to_string(port);
  const auto from = graph_parameter_property(group.id, settings->id, field);
  std::vector<AnimationTrack> tracks;
  const auto capture = [&](const Uuid& owner, const NodeGraphTag& parent) {
    for (const auto& call : parent.nodes) if (call.kind == K::group && call.group_definition == group.id && call.settings_source.empty())
      for (const auto& track : doc.base_animation_tracks()) if (track.owner == ref.owner &&
          (track.property == from || track.property == from + ".x" || track.property == from + ".y" || track.property == from + ".z")) {
        auto copy = track; copy.owner = owner;
        copy.property.replace(0, from.size(), graph_parameter_property(parent.id, call.id, "socket." + spec.id.text())); tracks.push_back(std::move(copy));
      }
  };
  for (const auto& owner : graph_objects(doc)) for (const auto& parent : doc.object_of(owner)->node_graphs) capture(owner, parent);
  for (const auto& parent : doc.node_groups()) capture(parent.id, parent);
  group.group_inputs.push_back(spec);
  const auto in = std::ranges::find(group.nodes, K::group_input, &PropertyGraphNode::kind);
  if (in == group.nodes.end()) return false;
  connect(*std::ranges::find(group.nodes, id, &PropertyGraphNode::id), port, in->id, spec.id.text());
  return doc.replace_graph(ref, std::move(group)) && tracks_into(doc, tracks);
}
bool expose_graph_output(Document& doc, const NodeGraphRef& context, const Uuid& id, std::string_view socket) {
  const auto ref = graph_authored_ref(doc, context); const auto* definition = doc.find_node_group(ref.tag);
  if (!definition) return false;
  const auto resolved = resolved_graph_settings(*definition); const auto* node = graph_node(resolved, id);
  if (!node || !graph_node_type(node->kind)->has_output || graph_named_outputs(node->kind) == socket.empty()) return false;
  if (graph_is_group(node->kind)) {
    const auto sockets = graph_group_sockets(doc, *node, true);
    if (std::ranges::none_of(sockets, [&](const auto& spec) { return spec.id.text() == socket; })) return false;
  } else if (graph_has_target(node->kind)) {
    auto properties = graph_query_outputs(node->kind);
    if (graph_has_reference(node->kind)) {
      const auto target = resolve_graph_reference(doc, context.owner, node->reference); if (!target) return false;
      properties = graph_read_properties(doc, *target);
    }
    if (std::ranges::none_of(properties, [&](const auto& property) { return property.id == socket; })) return false;
  }
  auto group = *definition; auto spec = graph_output_socket(doc, context.owner, *node, socket, &resolved); spec.id = make_uuid_v7();
  if (!node->name.empty() && socket.empty()) spec.name = node->name;
  const auto out = std::ranges::find(group.nodes, K::group_output, &PropertyGraphNode::kind);
  if (out == group.nodes.end()) return false;
  group.group_outputs.push_back(spec);
  // Record the stable socket identity before configuration remaps existing rows.
  out->input_properties.push_back(spec.id.text());
  connect(*out, group.group_outputs.size() - 1, id, std::string(socket));
  return doc.replace_graph(ref, std::move(group));
}
} // namespace vecto::core
