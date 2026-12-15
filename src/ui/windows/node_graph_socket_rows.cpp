#include "node_graph_socket_rows.hpp"
#include "attribute_tooltips.hpp"
#include "node_graph_card_paint.hpp"
#include "node_graph_preferences.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/fx_graph_groups.hpp"
#include "vecto/core/node_graph_group_edit.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/node_graph_tracking.hpp"

#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
bool node_graph_socket_card(core::PropertyGraphNodeKind kind) {
  return core::graph_has_socket_controls(kind) || core::graph_is_group(kind) || kind == core::PropertyGraphNodeKind::group_value || core::graph_has_target(kind) ||
      core::fx_graph_node_kind(kind);
}
namespace {
core::GraphSocketDefinition image_socket(std::string id, std::string name, std::string description) {
  core::GraphSocketDefinition socket;
  socket.id = core::Uuid{id};
  socket.name = std::move(name);
  socket.type = core::GraphSocketType::image;
  socket.description = std::move(description);
  return socket;
}
core::GraphSocketType parameter_socket_type(core::AnimationValueType type) {
  using T = core::AnimationValueType;
  switch (type) {
    case T::integer: return core::GraphSocketType::integer;
    case T::boolean: return core::GraphSocketType::boolean;
    case T::color: return core::GraphSocketType::color;
    case T::text: return core::GraphSocketType::string;
    default: return core::GraphSocketType::number;
  }
}
// FX Graph nodes: image sockets, then the parameters value wires drive; an FX node's settings
// are on its FX card. `member` is the node's FX, whose side inputs follow its primary Image
// input. `graph` holds the controls the Input node outputs.
NodeGraphSocketRows fx_graph_socket_rows(const core::Document& document, const core::Uuid& definition,
                                         const core::NodeGraphTag* graph, const core::PropertyGraphNode& node,
                                         const core::EffectEntry* member_entry, bool object_graph) {
  using K = core::PropertyGraphNodeKind;
  const auto member = member_entry ? member_entry->type : core::EffectType::unknown;
  NodeGraphSocketRows rows;
  rows.image_output_settings = object_graph && node.kind == K::fx_output;
  // Precision is a grey Data output's (a Data RGB result keeps four channels).
  rows.image_output_data = rows.image_output_settings && !core::image_output_rgb(node) &&
                           core::image_output_interpretation(node) == core::ImageOutputInterpretation::data;
  rows.image_source_settings = object_graph && (node.kind == K::fx_rasterize || member == core::EffectType::object_image);
  // Rasterize (docs/features/procedural-materials.md, section 4.1): geometry in, image out.
  // Rasterize Attribute draws each curve with one of its named attributes instead of fills.
  if (node.kind == K::fx_rasterize) {
    rows.rasterize_attribute = object_graph && member == core::EffectType::rasterize_attribute;
    core::GraphSocketDefinition geometry;
    geometry.id = core::Uuid{"port.0"};
    geometry.name = "Geometry";
    geometry.type = core::GraphSocketType::geometry;
    geometry.description = rows.rasterize_attribute
        ? "The geometry whose curves are drawn with the named attribute (Store Named Attribute writes one). "
          "The image's frame is the geometry's visual bounds."
        : "The geometry drawn into the image with this node's fills and strokes (its Fill tab). "
          "The image's frame is the geometry's visual bounds.";
    rows.inputs.push_back(std::move(geometry));
    rows.outputs.push_back(image_socket({}, "Image", rows.rasterize_attribute
        ? "Each curve filled with its attribute value: the number itself as Data, shown as grey. Wire it into FX "
          "nodes or the Image Output."
        : "The geometry drawn with this node's fills. Wire it into FX nodes or the Image Output."));
    return rows;
  }
  if (node.kind == K::fx_input) {
    rows.outputs.push_back(image_socket(std::string(core::kFxGraphInput), "Input", "The image the FX Graph's Input setting chooses."));
    rows.outputs.push_back(image_socket(std::string(core::kFxGraphOriginal), "Object Original", "The object's appearance before its FX stack."));
    if (graph)
      for (auto control : graph->group_inputs) {
        control.description = "A control of this FX Graph, set in its inspector controls. Wire it into FX parameters.";
        rows.outputs.push_back(std::move(control));
      }
    core::GraphSocketDefinition expose;
    expose.id = core::Uuid{core::kFxGraphNewControl};
    expose.name = "+ Control";
    expose.type = core::GraphSocketType::number;
    expose.description = "Drag onto an FX or Merge node and pick a parameter, or onto a value node's input, to show it in "
                         "the FX Graph's inspector controls.";
    rows.outputs.push_back(std::move(expose));
    return rows;
  }
  if (node.kind == K::fx_repeat_begin) {
    // Repeat zones (docs/features/fx-graph.md, section 17).
    rows.inputs.push_back(image_socket("port.0", "Image", "The image the Repeat zone starts from."));
    rows.outputs.push_back(image_socket(std::string(core::kFxGraphRepeatImage), "Image",
        "The zone's input, the same on every pass. Wire it into the zone to start each pass from it."));
    rows.outputs.push_back(image_socket(std::string(core::kFxGraphRepeatPrevious), "Previous Image",
        "The previous pass's result (the zone's input on the first pass). Wire it into the zone so each pass "
        "builds on the last."));
    core::GraphSocketDefinition iteration;
    iteration.id = core::Uuid{core::kFxGraphRepeatIteration};
    iteration.name = "Iteration";
    iteration.type = core::GraphSocketType::number;
    iteration.description = "The pass number, from 0. Wire it into parameters of nodes inside the zone, or into a "
                            "Switch's Index to change filters from pass to pass.";
    rows.outputs.push_back(std::move(iteration));
    return rows;
  }
  const auto sides = core::fx_graph_side_inputs(member);
  const auto mask = core::fx_graph_mask_port(node.kind, member);
  rows.mask_input = mask;
  for (std::size_t port = 0; port < core::fx_graph_input_count(node.kind, member); ++port) {
    std::string description = port == mask && node.kind == K::fx_output
        ? "Limits the FX Graph's result: where the wired image's coverage is zero the FX Graph passes its input "
          "through. Its settings are on the FX Graph's Mask tab."
        : port == mask ? std::string(core::kFxGraphMaskDescription)
        : node.kind == K::fx_output && object_graph
        ? "This output's image. The object draws its Main output in place of its fill and stroke, and its own "
          "FX apply to that image; the canvas Channel Picker shows the others."
        : node.kind == K::fx_output ? "The FX Graph's result."
        : node.kind == K::fx_merge && port == 0 ? "The image Front is merged into."
        : node.kind == K::fx_merge
        ? "The image merged into Back: moved by the Front transform, then combined by Apply Mode or Operator, "
          "Blend and the channels on the Merge tab."
        : port > 0 && port <= sides.size() ? std::string(sides[port - 1].description)
        : member == core::EffectType::fx_repeat
        ? "One pass's result: the next pass reads it as Previous Image. Connect the zone's last node here."
        : member == core::EffectType::fx_switch
        ? "Passed on when Index selects this input (A is 0). Index wraps over the inputs up to the last "
          "connected one; only the selected input's nodes run."
        : member == core::EffectType::fx_baker
        ? "The image the FX Baker stores. While a frame is baked, the nodes that only feed it do not run."
        : member == core::EffectType::combine_channels
        ? "The image whose channel Red From picks becomes the result's red channel. A Data image gives its "
          "value; a Color image gives what you see. Unconnected, red is 0."
        : "The image this FX processes.";
    rows.inputs.push_back(image_socket("port." + std::to_string(port),
        std::string(core::fx_graph_input_name(node.kind, port, member)), std::move(description)));
  }
  // Field sockets of an object graph's FX node (MAT-012), wired or not.
  const auto field_sockets = object_graph && graph && core::fx_graph_member_node(node.kind)
      ? core::graph_fx_field_sockets(*graph, node) : std::vector<core::GraphFxFieldSocket>{};
  const auto field_socket = [&](const core::GraphFxFieldSocket& socket) {
    core::GraphSocketDefinition definition;
    definition.id = core::Uuid{"field." + socket.field};
    definition.name = socket.label;
    definition.type = core::GraphSocketType::field;
    definition.description = "A Field wired here drives " + socket.label +
        " across the image, like a Field on the same Style FX parameter. Its Mask or Value settings are in this "
        "node's Fields list in Attributes.";
    return definition;
  };
  // Image ports keep their numbers: unused ones up to the parameters are unnamed and hidden.
  if (!node.input_properties.empty() || !field_sockets.empty())
    while (rows.inputs.size() < core::kFxGraphMaxInputs)
      rows.inputs.push_back(image_socket("port." + std::to_string(rows.inputs.size()), {}, {}));
  // Parameters a value wire drives: their sockets replace their setting rows (MAT-010b).
  std::vector<std::string> driven;
  if (member_entry && !node.input_properties.empty()) {
    const auto parameters = core::graph_effect_properties(document, definition, *member_entry);
    for (const auto& field : node.input_properties) {
      if (const auto parameter = core::graph_field_socket_parameter(field); !parameter.empty()) {
        const auto found = std::ranges::find(field_sockets, parameter, &core::GraphFxFieldSocket::field);
        rows.inputs.push_back(found != field_sockets.end() ? field_socket(*found) : core::GraphSocketDefinition{});
        continue;
      }
      const auto property = core::effect_animation_property(node.id, field);
      const auto found = std::ranges::find(parameters, property, &core::GraphTagProperty::id);
      core::GraphSocketDefinition socket;
      socket.id = core::Uuid{"param." + field};
      socket.name = found == parameters.end() ? field : found->label;
      socket.type = found == parameters.end() ? core::GraphSocketType::number : parameter_socket_type(found->type);
      socket.description = "Drives this parameter. Disconnect the wire to return it to its own value and keys.";
      if (core::graph_input(node, rows.inputs.size())) driven.push_back(field);
      rows.inputs.push_back(std::move(socket));
    }
  }
  // Parameters without a socket yet: a wire dropped on one adds it.
  for (const auto& socket : field_sockets)
    if (!socket.exists && socket.port == rows.inputs.size()) rows.inputs.push_back(field_socket(socket));
  // The Fields tab lists them in the FX's parameter order, whatever order they were wired in.
  for (const auto& socket : field_sockets)
    if (socket.port < rows.inputs.size() && rows.inputs[socket.port].type == core::GraphSocketType::field)
      rows.field_ports.push_back(socket.port);
  // On nodes (MAT-010b), or this card's Show Settings on Card (MAT-010c): the FX's settings as
  // card rows; all of them are also in Attributes.
  if (member_entry && core::fx_graph_member_node(node.kind) && node.kind != K::fx_rasterize && node_card_shows_settings(node)) {
    rows.fx_rows = node_graph_fx_rows(document, definition, *member_entry, driven);
    // Each row has its socket on its left: a driven setting's parameter socket, or one not yet
    // added, numbered after the node's inputs; a value wire connected there adds it.
    const auto parameters = core::graph_effect_properties(document, definition, *member_entry);
    for (auto& row : rows.fx_rows) {
      const auto field = node_graph_fx_field(row.spec.id);
      // Sockets take their row's label ("Intensity", not "Light Intensity").
      if (row.driven) {
        row.port = core::fx_graph_parameter_port(node, field);
        if (row.port && *row.port < rows.inputs.size()) rows.inputs[*row.port].name = row.spec.label;
        continue;
      }
      if (!core::fx_graph_parameter_field(field)) continue;
      const auto found = std::ranges::find(parameters, core::effect_animation_property(node.id, field),
                                           &core::GraphTagProperty::id);
      if (found == parameters.end()) continue;
      // Parameter ports follow the image ports, which keep their numbers.
      while (rows.inputs.size() < core::kFxGraphMaxInputs)
        rows.inputs.push_back(image_socket("port." + std::to_string(rows.inputs.size()), {}, {}));
      core::GraphSocketDefinition socket;
      socket.id = core::Uuid{"param." + std::string(field)};
      socket.name = row.spec.label;
      socket.type = parameter_socket_type(found->type);
      socket.description = "Drop a value wire here to drive this setting, or drag out from it to add a node "
                           "that drives it.";
      row.port = rows.inputs.size();
      rows.inputs.push_back(std::move(socket));
    }
  }
  if (node.kind != K::fx_output)
    rows.outputs.push_back(image_socket({}, "Image", member == core::EffectType::fx_repeat
        ? "The zone's result: the last pass, or every pass layered when Collect Passes is on."
        : member == core::EffectType::object_image
        ? "The Source object drawn as an image at its place in the document: Original (before its FX) or "
          "Rendered (after them), read as RGBA, Alpha or Luma."
        : member == core::EffectType::combine_channels
        ? "One Color image holding the four picked channels as you see them (a Data 0.5 shows and saves as 0.5), "
          "across the union of the inputs' frames."
        : "This node's result."));
  return rows;
}
// A group card, Group Input or Group Output of an FX Graph view (fx_graph_groups.hpp): each
// socket stands for the flat output its wire reads, named and typed like that output.
NodeGraphSocketRows fx_group_socket_rows(const core::Document& document, const core::Uuid& owner, const core::Uuid& graph_id,
                                         const core::NodeGraphTag& graph, const core::PropertyGraphNode& node) {
  using K = core::PropertyGraphNodeKind;
  const auto socket = [&](const core::FxGroupSocketKey& key) {
    core::GraphSocketDefinition result;
    result.id = key.id;
    result.type = core::GraphSocketType::number;
    const auto* source = core::graph_node(graph, key.node);
    QString name = source ? node_graph_card_title(*source) : QStringLiteral("Value");
    if (source) {
      const auto rows = node_graph_socket_rows(document, *source, owner, graph_id);
      const auto output = std::ranges::find_if(rows.outputs, [&](const core::GraphSocketDefinition& spec) {
        return node_graph_output_socket(*source, spec) == key.socket;
      });
      if (output != rows.outputs.end()) {
        result.type = output->type;
        if (rows.outputs.size() > 1) name += QStringLiteral(" · ") + QString::fromStdString(output->name);
      } else {
        result.type = core::graph_output_socket(document, owner, *source, key.socket, &graph).type;
      }
    }
    result.name = key.name.empty() ? name.toStdString() : key.name;
    result.description = "A wire crossing this group's boundary, from " + name.toStdString() + ".";
    return result;
  };
  const auto sockets = [&](bool outputs) {
    std::vector<core::GraphSocketDefinition> result;
    for (const auto& key : core::fx_group_interface(graph, node.group_definition, outputs)) result.push_back(socket(key));
    return result;
  };
  NodeGraphSocketRows rows;
  if (node.kind == K::group || node.kind == K::group_output) rows.inputs = sockets(node.kind == K::group_output);
  if (node.kind == K::group || node.kind == K::group_input) rows.outputs = sockets(node.kind == K::group);
  if (node.kind != K::group) rows.hint = QStringLiteral("Wires crossing the group's edge");
  return rows;
}
}  // namespace
NodeGraphSocketRows node_graph_socket_rows(const core::Document& document, const core::PropertyGraphNode& node, const core::Uuid& owner,
                                           const core::Uuid& graph_id) {
  if (core::graph_is_group(node.kind) && !graph_id.empty())
    if (const auto* effects = document.effects.effect_entries(owner)) {
      const auto container = std::ranges::find(*effects, graph_id, &core::EffectEntry::id);
      if (container != effects->end() && container->type == core::EffectType::fx_graph &&
          core::fx_group(*container->graph, node.group_definition))
        return fx_group_socket_rows(document, owner, graph_id, *container->graph, node);
    }
  if (core::fx_graph_node_kind(node.kind)) {
    const auto* effects = document.effects.effect_entries(owner);
    const core::EffectEntry* member{};
    const core::NodeGraphTag* graph{};
    if (effects) {
      const auto found = std::ranges::find(*effects, node.id, &core::EffectEntry::id);
      if (found != effects->end()) member = &*found;
      const auto container = std::ranges::find(*effects, graph_id, &core::EffectEntry::id);
      if (container != effects->end() && container->type == core::EffectType::fx_graph) graph = &*container->graph;
      return fx_graph_socket_rows(document, owner, graph, node, member, false);
    }
    // An object's graph holds its FX nodes' members itself (graph_effects.hpp). Callers that name
    // no graph (the bridge's port checks) get the graph of the owner holding the node.
    const auto* attached = core::node_graph(document, core::NodeGraphRef{owner, graph_id});
    if (!attached && graph_id.empty())
      if (const auto* object = document.object_of(owner))
        for (const auto& tag : object->node_graphs)
          if (core::graph_node(tag, node.id)) {
            attached = &tag;
            break;
          }
    if (attached) {
      const auto members = core::graph_effects(*attached);
      const auto found = std::ranges::find(members, node.id, &core::EffectEntry::id);
      if (found != members.end()) member = &*found;
      graph = attached;
    }
    return fx_graph_socket_rows(document, owner, graph, node, member, true);
  }
  if (core::graph_has_target(node.kind)) {
    NodeGraphSocketRows rows;
    if (core::graph_is_query(node.kind)) rows.properties = core::graph_query_outputs(node.kind);
    else if (const auto target = core::resolve_graph_reference(document, owner, node.reference))
      rows.properties = core::graph_node_properties(document, *target, node);
    if (core::graph_node_type(node.kind)->has_output) for (const auto& property : rows.properties) {
      core::GraphSocketDefinition socket; socket.id = core::Uuid{property.id}; socket.name = property.label;
      rows.outputs.push_back(std::move(socket));
    }
    return rows;
  }
  return {core::graph_group_sockets(document, node, false), core::graph_group_sockets(document, node, true),
      core::graph_group_controls(document, node), {}};
}
bool NodeGraphSocketRows::sameSchema(const NodeGraphSocketRows& other) const {
  return inputs == other.inputs && outputs == other.outputs && properties == other.properties &&
         mask_input == other.mask_input && image_output_settings == other.image_output_settings &&
         image_output_data == other.image_output_data && image_source_settings == other.image_source_settings &&
         rasterize_attribute == other.rasterize_attribute &&
         field_ports == other.field_ports && node_graph_fx_same_rows(fx_rows, other.fx_rows);
}
std::vector<core::NativeGraphProperty> NodeGraphSocketRows::fields(std::size_t port) const {
  if (port >= inputs.size()) return {};
  const auto& socket = inputs[port];
  using T = core::GraphSocketType;
  if (socket.type == T::geometry || socket.type == T::field || socket.type == T::particles || socket.type == T::prototypes ||
      socket.type == T::image) return {};
  const auto prefix = "socket." + socket.id.text();
  std::vector<core::NativeGraphProperty> result;
  for (const auto& field : controls.properties)
    if (field.id == prefix || field.id.starts_with(prefix + ".")) result.push_back(field);
  return result;
}
core::NativeGraphProperty node_graph_geometry_property_field() {
  core::NativeGraphProperty field{"@geometry-property", "Property", std::int64_t{}};
  for (const auto& spec : core::kGraphGeometryProperties) {
    if (!field.choices.empty()) field.choices += '|';
    field.choices += spec.label;
  }
  return field;
}
std::vector<core::NativeGraphProperty> node_graph_image_output_fields(bool data) {
  core::NativeGraphProperty interpretation{std::string(kNodeGraphImageInterpretation), "Interpretation", std::int64_t{}};
  interpretation.choices = "Color|Data|Data RGB";
  core::NativeGraphProperty main{std::string(kNodeGraphImageMain), "Main", false};
  std::vector<core::NativeGraphProperty> fields{std::move(interpretation), std::move(main)};
  if (data) {
    core::NativeGraphProperty precision{std::string(kNodeGraphImagePrecision), "Precision", std::int64_t{}};
    precision.choices = "16-bit|8-bit";
    fields.push_back(std::move(precision));
  }
  return fields;
}
core::NativeGraphProperty node_graph_image_source_field() {
  core::NativeGraphProperty interpretation{std::string(kNodeGraphImageSourceInterpretation), "Interpretation",
                                           std::int64_t{}};
  interpretation.choices = "Color|Data";
  return interpretation;
}
bool node_graph_image_structure_row(std::string_view row) {
  return row == kNodeGraphImageInterpretation || row == kNodeGraphImageMain || row == kNodeGraphImagePrecision ||
         row == kNodeGraphImageSourceInterpretation || row == kNodeGraphRasterizeAttributeName;
}
QString node_graph_image_structure_help(std::string_view row) {
  if (row == kNodeGraphImageMain) return attribute_tooltip(QStringLiteral("NodeGraphImageOutputMain"));
  if (row == kNodeGraphImagePrecision) return attribute_tooltip(QStringLiteral("NodeGraphImageOutputPrecision"));
  if (row == kNodeGraphImageSourceInterpretation) return attribute_tooltip(QStringLiteral("NodeGraphImageSourceInterpretation"));
  if (row == kNodeGraphRasterizeAttributeName) return attribute_tooltip(QStringLiteral("NodeGraphRasterizeAttributeName"));
  return attribute_tooltip(QStringLiteral("NodeGraphImageOutputInterpretation"));
}
std::optional<core::AnimationValue> node_graph_structure_value(const core::PropertyGraphNode& node, std::string_view row) {
  if (row == "@geometry-property" || row == kNodeGraphImageInterpretation || row == kNodeGraphImageSourceInterpretation)
    return core::AnimationValue{node.integer};
  if (row == kNodeGraphImageMain) return core::AnimationValue{node.boolean_values[0]};
  if (row == kNodeGraphRasterizeAttributeName) return core::AnimationValue{std::string(core::rasterize_attribute_name(node))};
  if (row == kNodeGraphImagePrecision)
    return core::AnimationValue{static_cast<std::int64_t>(core::image_output_precision(node) == core::ImageOutputPrecision::bits8)};
  return std::nullopt;
}
std::vector<NodeGraphSocketCardRow> node_graph_socket_card_rows(const core::PropertyGraphNode& node,
                                                               const NodeGraphSocketRows& sockets) {
  std::vector<NodeGraphSocketCardRow> rows;
  if (core::graph_has_target(node.kind)) {
    for (auto& field : node_graph_card_fields(node)) rows.push_back({std::move(field.spec), field.port});
    const auto* reference = core::graph_samples_track(node.kind) ? "@track" : "@reference";
    rows.push_back({{reference, "Reference", std::string{}}, std::nullopt});
    rows.push_back({{"@outputs", "Property sockets", std::string{}}, std::nullopt});
  }
  if (node.kind == core::PropertyGraphNodeKind::geometry_property)
    rows.push_back({node_graph_geometry_property_field(), std::nullopt});
  if (node.kind == core::PropertyGraphNodeKind::data_table)
    rows.push_back({{std::string(kNodeGraphDataCell), "Data Source", std::string{}}, std::nullopt});
  if (sockets.image_output_settings)
    for (auto& field : node_graph_image_output_fields(sockets.image_output_data)) rows.push_back({std::move(field), std::nullopt});
  if (sockets.rasterize_attribute)
    rows.push_back({{std::string(kNodeGraphRasterizeAttributeName), "Attribute", std::string{}}, std::nullopt});
  if (sockets.image_source_settings) rows.push_back({node_graph_image_source_field(), std::nullopt});
  for (std::size_t port = 0; port < sockets.inputs.size(); ++port)
    for (auto& spec : sockets.fields(port)) rows.push_back({std::move(spec), port});
  return rows;
}
void node_graph_apply_structure(core::NodeGraphTag& graph, const core::Uuid& id, std::string_view row, int value) {
  const auto node = std::ranges::find(graph.nodes, id, &core::PropertyGraphNode::id);
  if (node == graph.nodes.end()) return;
  if (row == kNodeGraphImageSourceInterpretation) {
    if (core::image_source_node_kind(node->kind)) node->integer = value ? 1 : 0;
    return;
  }
  if (node_graph_image_structure_row(row)) {
    if (node->kind != core::PropertyGraphNodeKind::fx_output) return;
    if (row == kNodeGraphImageMain) {
      if (value) core::set_main_image_output(graph, id);
    } else if (row == kNodeGraphImagePrecision) {
      core::set_image_output_precision(*node, value ? core::ImageOutputPrecision::bits8 : core::ImageOutputPrecision::bits16);
    } else {
      // Color, Data or Data RGB (MAT-005e).
      node->integer = std::clamp<std::int64_t>(value, 0, core::kImageOutputDataRgb);
    }
    return;
  }
  if (node->integer == value) return;
  const auto previous = core::graph_loop_sockets(*node, true);
  node->integer = value;
  const auto next = core::graph_loop_sockets(*node, true);
  // Choosing an attribute is a socket-schema edit. Retyping disconnects consumers
  // atomically, just like a group interface socket type change.
  if (previous.empty() || next.empty() || previous.front().type == next.front().type) return;
  for (auto& consumer : graph.nodes)
    for (std::size_t port = 0; port < consumer.inputs.size(); ++port)
      if (consumer.inputs[port] == id) {
        consumer.inputs[port].reset();
        if (port < consumer.input_outputs.size()) consumer.input_outputs[port].clear();
      }
}
bool node_graph_structure_row(std::string_view row) {
  return row == "@geometry-property" || node_graph_image_structure_row(row);
}
std::string node_graph_output_socket(const core::PropertyGraphNode& node, const core::GraphSocketDefinition& socket) {
  return node.kind == core::PropertyGraphNodeKind::group_value || node.kind == core::PropertyGraphNodeKind::set_point_position ||
      node.kind == core::PropertyGraphNodeKind::fx_stage || node.kind == core::PropertyGraphNodeKind::fx_merge ? "" : socket.id.text();
}
void node_graph_apply_structure_text(core::NodeGraphTag& graph, const core::Uuid& id, std::string_view row,
                                     const std::string& text) {
  const auto node = std::ranges::find(graph.nodes, id, &core::PropertyGraphNode::id);
  if (node == graph.nodes.end() || row != kNodeGraphRasterizeAttributeName ||
      node->kind != core::PropertyGraphNodeKind::fx_rasterize || !core::valid_graph_string(text))
    return;
  node->string_values[0] = text;
}
QString node_graph_socket_help(const core::GraphSocketDefinition& socket) {
  return QString::fromUtf8(core::graph_socket_type_name(socket.type).data()) + "\n" +
      QString::fromStdString(socket.description + (socket.unit.empty() ? "" : "\nUnit: " + socket.unit));
}
}
