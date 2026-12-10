#include "automation_graphs.hpp"
#include "automation_protocol.hpp"
#include "../windows/node_graph_noise_rows.hpp"
#include "../windows/node_graph_port_types.hpp"
#include "../windows/node_graph_socket_rows.hpp"
#include "../windows/material_texture_source.hpp"
#include "vecto/core/automation_graphs.hpp"
#include "vecto/core/graph_shader.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_lists.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/node_graph_modeling.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/node_presets.hpp"
#include "vecto/core/property_link.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QJsonArray>
#include <algorithm>
#include <array>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace win = vecto::ui::windows;
namespace {
constexpr int kReceiptRefusals = 48;
constexpr std::array kLinkModes{"replace", "add", "multiply"};  // graph_edit link_mode tokens
QJsonValue plain(const AnimationValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return *n;
  if (const auto* i = std::get_if<std::int64_t>(&v)) return static_cast<qint64>(*i);
  if (const auto* b = std::get_if<bool>(&v)) return *b;
  if (const auto* s = std::get_if<std::string>(&v)) return text(*s);
  return value(v);  // colour object
}
QJsonValue id_or_null(const Uuid& id) { return id.empty() ? QJsonValue() : QJsonValue(text(id.text())); }
QJsonObject point(Point p) { return {{"x", p.x}, {"y", p.y}}; }
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
std::vector<std::string> strings(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!present(o, key)) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", (key.toStdString() + " is an array of IDs").c_str());
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", ("Too many entries in " + key.toStdString()).c_str());
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
QJsonObject graph_ref(const NodeGraphRef& ref) {
  QJsonArray path;
  for (const auto& id : ref.path) path.append(text(id.text()));
  return {{"owner", text(ref.owner.text())}, {"graph", text(ref.tag.text())}, {"path", path}};
}
std::optional<GraphValue> inspected(const GraphEvaluation& evaluation, const NodeGraphRef& ref, const Uuid& node) {
  for (const auto& item : evaluation.order)
    if (item.node == node && item.socket.empty() && item.graph.owner == ref.owner && item.graph.tag == ref.tag) return item.value;
  return std::nullopt;
}
// A Material graph Procedural Noise's Position, Offset, Rotation and Scale sockets (shader-graph.md 5.4).
bool material_noise_vector(const Document& document, const Uuid& owner, const PropertyGraphNode& node, std::size_t port) {
  return node.kind == PropertyGraphNodeKind::noise && port < win::kNodeGraphMaterialNoiseVectorPorts &&
      document.surface_materials.graph(owner) != nullptr;
}
QString input_label(const Document& document, const Uuid& owner, const PropertyGraphNode& node, std::size_t port) {
  if (material_noise_vector(document, owner, node, port)) {
    const auto label = win::node_graph_material_noise_socket_label(port);
    return QString::fromUtf8(label.data(), static_cast<qsizetype>(label.size()));
  }
  if (win::node_graph_socket_card(node.kind)) {
    const auto rows = win::node_graph_socket_rows(document, node, owner);
    if (graph_has_target(node.kind) && port < node.input_properties.size())
      if (const auto spec = graph_socket_property(rows.properties, node.input_properties[port])) return text(spec->label);
    if (port < rows.inputs.size()) return text(rows.inputs[port].name);
  }
  if (const auto* socket = graph_set_appearance_socket(node.kind, port))
    return QString::fromUtf8(socket->label.data(), static_cast<qsizetype>(socket->label.size()));
  if (const auto type = graph_is_native(node.kind) ? graph_native_type(node) : nullptr) {
    const auto first = graph_native_input_count(node);
    if (port >= first && port - first < type->properties.size()) return text(type->properties[port - first].label);
  }
  return {};
}
QJsonArray outputs(const Document& document, const Uuid& owner, const PropertyGraphNode& node,
                   const std::optional<GraphValue>& value) {
  QJsonArray result;
  const auto add = [&](const std::string& socket, const std::string& label) {
    result.append(QJsonObject{{"socket", text(socket)}, {"label", text(label)},
        {"type", graph_port_output_type(document, owner, node, socket, socket.empty() ? value : std::nullopt)}});
  };
  if (win::node_graph_socket_card(node.kind) && node.kind != PropertyGraphNodeKind::set_point_position) {
    for (const auto& spec : win::node_graph_socket_rows(document, node, owner).outputs)
      add(win::node_graph_output_socket(node, spec), spec.name);
  } else if (graph_is_modeling(node.kind)) {
    for (const auto& spec : graph_modeling_sockets(node, true)) add(spec.id.text(), spec.name);
  } else if (graph_is_loop(node.kind) || node.kind == PropertyGraphNodeKind::geometry_property) {
    for (const auto& spec : graph_loop_sockets(node, true)) add(spec.id.text(), spec.name);
  } else if (graph_shader_named_outputs(node.kind)) {
    for (const auto& output : graph_shader_outputs(node.kind)) add(std::string(output.id), std::string(output.label));
  } else if (graph_node_type(node.kind)->has_output) add({}, "Output");
  return result;
}
// A Field socket's label: a Primitive node's setting label, otherwise the parameter itself.
std::string field_socket_label(const std::vector<GraphFxFieldSocket>& sockets, std::string_view field) {
  const auto found = std::ranges::find(sockets, field, &GraphFxFieldSocket::field);
  return found == sockets.end() ? std::string(field) : found->label;
}
// A node whose Reference row picks a document object. Track nodes pick a track instead.
bool takes_object_reference(const PropertyGraphNode& node) {
  return graph_node_has_target(node) && !graph_samples_track(node.kind);
}
QJsonObject node_json(const Document& document, const GraphEvaluation& evaluation, const NodeGraphRef& ref,
                      const GraphNodeDescription& item) {
  const auto& node = *item.node;
  QJsonArray inputs, parameters;
  // An FX node's parameter sockets follow its image inputs (graph_effects.hpp).
  const std::size_t first_property = fx_graph_member_node(node.kind) ? kFxGraphMaxInputs : 0;
  // A Primitive node's Field sockets (MAT-012b): its Field-aware settings, wired or not.
  const auto primitive_sockets = graph_node_field_sockets(node);
  for (std::size_t port = 0; port < graph_input_count(node); ++port) {
    const auto& source = graph_input(node, port);
    const auto index = port - first_property;
    const bool named = port >= first_property && index < node.input_properties.size();
    const auto field = named ? graph_field_socket_parameter(node.input_properties[index]) : std::string_view{};
    inputs.append(QJsonObject{{"port", static_cast<qint64>(port)},
        {"type", graph_port_input_type(document, ref.owner, node, port)},
        {"property", named ? QJsonValue(text(node.input_properties[index])) : QJsonValue()},
        {"label", field.empty() ? input_label(document, ref.owner, node, port) : text(field_socket_label(primitive_sockets, field) + " Field")},
        {"source", source ? QJsonValue(QJsonObject{{"node", text(source->text())},
                                                   {"socket", text(graph_input_output(node, port))}}) : QJsonValue()}});
  }
  for (const auto& parameter : item.parameters)
    parameters.append(QJsonObject{{"target", text(parameter.owner.text())}, {"property", text(parameter.property)},
        {"field", text(parameter.field)}, {"type", text(animation_value_type_name(parameter.type))},
        {"value", plain(parameter.value)}, {"animated", parameter.animated}});
  const auto* type = graph_node_type(node.kind);
  QJsonObject result{{"id", text(node.id.text())}, {"kind", text(type->id)}, {"type", text(node.native_type)},
      {"label", text(graph_family_label(node.kind))}, {"name", text(node.name)}, {"position", point(node.position)},
      {"settings_source", id_or_null(node.settings_source)}, {"group_definition", id_or_null(node.group_definition)},
      {"settings_on_card", node.settings_on_card},
      {"inputs", inputs}, {"outputs", outputs(document, ref.owner, node, inspected(evaluation, ref, node.id))},
      {"parameters", parameters}};
  if (!primitive_sockets.empty()) {
    QJsonArray sockets;
    for (const auto& socket : primitive_sockets)
      sockets.append(QJsonObject{{"property", text(std::string(kGraphFieldSocketPrefix) + socket.field)},
                                 {"setting", text(socket.field)}, {"label", text(socket.label)},
                                 {"port", static_cast<qint64>(socket.port)}, {"wired", socket.exists}});
    // Wire one with graph connect, property "field:<setting>"; its layer is the node's Fields list.
    result["field_sockets"] = sockets;
  }
  if (node.kind == PropertyGraphNodeKind::fx_output) {  // an object graph's named output (procedural-materials.md 5)
    const auto* graph = node_graph(document, ref);
    const auto* main = graph ? graph_main_image_output(*graph) : nullptr;
    result["image_output"] = QJsonObject{{"name", text(image_output_name(node))},
        {"interpretation", text(image_output_mode_name(node))},
        {"main", main && main->id == node.id},
        {"precision", image_output_precision_bits(image_output_precision(node))},
        {"normal", text(normal_map_enum_name(image_output_normal_convention(node)))}};
  }
  // A Rasterize or Object Image node's Interpretation (procedural-materials.md 14.2).
  const auto object_image = [&] {
    const auto* graph = node.kind == PropertyGraphNodeKind::fx_stage ? node_graph(document, ref) : nullptr;
    if (!graph) return false;
    const auto members = graph_effects(*graph);
    const auto member = std::ranges::find(members, node.id, &EffectEntry::id);
    return member != members.end() && member->type == EffectType::object_image;
  };
  if (node.kind == PropertyGraphNodeKind::fx_rasterize || object_image()) {
    QJsonObject source{{"interpretation", text(image_output_interpretation_name(image_source_interpretation(node)))}};
    // Rasterize Attribute (procedural-materials.md 4.1): the attribute it draws.
    const auto* graph = node.kind == PropertyGraphNodeKind::fx_rasterize ? node_graph(document, ref) : nullptr;
    std::span<const EffectEntry> members;
    if (graph) members = graph_effects(*graph);
    const auto member = std::ranges::find(members, node.id, &EffectEntry::id);
    if (member != members.end() && member->type == EffectType::rasterize_attribute)
      source["attribute"] = text(std::string(rasterize_attribute_name(node)));
    result["image_source"] = source;
  }
  if (node.kind == PropertyGraphNodeKind::fx_stage)  // Object Image reading a lower graph's output by name
    if (const auto lower = graph_lower_output_name(node); !lower.empty()) result["graph_output"] = text(std::string(lower));
  // The object the node reads (its Reference row; graph_edit set_reference). `resolved` is the
  // object the reference names for this graph's owner, or null while it names none.
  if (takes_object_reference(node)) {
    const auto resolved = resolve_graph_reference(document, ref.owner, node.reference);
    result["reference"] = QJsonObject{{"mode", node.reference.absolute ? "absolute" : "relative"},
        {"object", id_or_null(node.reference.target)},
        {"relative_path", text(graph_reference_path(node.reference))},
        {"resolved", resolved ? QJsonValue(text(resolved->text())) : QJsonValue()}};
  }
  // Image / Canvas Texture (shader-graph.md 12): the source; graph_edit set_texture_source.
  if (graph_shader_texture(node.kind)) {
    static constexpr std::array<const char*, 6> kinds{"none", "image", "artboard", "group", "material_channel", "imported"};
    const auto& source = node.texture_source;
    QJsonObject texture{{"kind", kinds.at(std::size_t(source.kind))}, {"target", id_or_null(source.target)}};
    if (source.kind == GraphTextureSourceKind::material_channel) texture["channel"] = text(source.channel);
    if (source.kind == GraphTextureSourceKind::imported) texture["texture"] = static_cast<qint64>(source.texture);
    if (source.kind == GraphTextureSourceKind::group)
      texture["bounds"] = QJsonArray{source.bounds.x, source.bounds.y, source.bounds.width, source.bounds.height};
    // The image file an Image Texture reads; its frame range settings are ordinary settings.
    if (source.kind == GraphTextureSourceKind::image) texture["path"] = text(win::graph_texture_path(document, node));
    result["texture_source"] = texture;
  }
  if (graph_is_list(node.kind)) {  // Field List / Effector List items in order (settings: "item.<id>.<setting>")
    QJsonArray items;
    for (const auto& entry : graph_list_items(node)) {
      const auto* kind = graph_list_item_type(node.kind, entry.type);
      items.append(QJsonObject{{"id", text(entry.id.text())}, {"type", text(entry.type)},
                               {"label", kind ? QJsonValue(text(kind->label)) : QJsonValue()}});
    }
    result["items"] = items;
  }
  return result;
}
QJsonArray sockets(const std::vector<GraphSocketDefinition>& list) {
  QJsonArray result;
  for (const auto& socket : list)
    result.append(QJsonObject{{"id", text(socket.id.text())}, {"name", text(socket.name)},
                              {"type", text(graph_socket_type_name(socket.type))}});
  return result;
}
QJsonObject graph_json(const Document& document, const GraphEvaluation& evaluation, const GraphDescription& item) {
  const auto& graph = *item.graph;
  QJsonArray nodes, diagnostics;
  for (const auto& node : item.nodes) nodes.append(node_json(document, evaluation, item.ref, node));
  for (const auto& [node, message] : item.diagnostics)
    diagnostics.append(QJsonObject{{"node", id_or_null(node)}, {"message", text(message)}});
  QJsonValue link;
  if (item.link)
    link = QJsonObject{{"target", text(item.link->target)},
        {"source", item.link->source ? QJsonValue(text(item.link->source->text())) : QJsonValue()},
        {"source_property", text(item.link->source_property)},
        {"mode", kLinkModes[static_cast<std::size_t>(item.link->mode)]}};
  auto result = graph_ref(item.ref);
  result["id"] = text(graph.id.text());
  result["name"] = text(graph.name);
  result["index"] = static_cast<qint64>(item.index);
  result["enabled"] = item.enabled;
  result["preset"] = text(graph.preset);
  result["instance"] = graph.instance_tag.empty() ? QJsonValue()
      : QJsonValue(QJsonObject{{"owner", text(graph.instance_owner.text())}, {"graph", text(graph.instance_tag.text())}});
  result["link"] = link;
  result["inputs"] = sockets(graph.group_inputs);
  result["outputs"] = sockets(graph.group_outputs);
  result["nodes"] = nodes;
  result["truncated"] = item.truncated;
  result["diagnostics"] = diagnostics;
  // A Material's graph: its program's use of the limits (shader-graph.md 6.7, 12).
  if (item.material)
    result["material"] = QJsonObject{{"varying", item.material->varying},
                                     {"reads_particles", item.material->reads_particles},
                                     {"instructions", qint64(item.material->instructions)},
                                     {"registers", qint64(item.material->registers)},
                                     {"pool_rows", qint64(item.material->pool_rows)}};
  return result;
}
}  // namespace

QString graph_port_input_type(const Document& document, const Uuid& owner, const PropertyGraphNode& node, std::size_t port) {
  if (material_noise_vector(document, owner, node, port)) return QStringLiteral("Vector3");
  if (win::node_graph_socket_card(node.kind)) {
    const auto rows = win::node_graph_socket_rows(document, node, owner);
    if (graph_has_target(node.kind)) return win::graph_input_type(node, port, rows.properties);
    if (port < rows.inputs.size()) return QString::fromUtf8(graph_socket_type_name(rows.inputs[port].type).data());
  }
  return win::graph_input_type(node, port);
}
QString graph_port_output_type(const Document& document, const Uuid& owner, const PropertyGraphNode& node,
                               std::string_view socket, const std::optional<GraphValue>& value) {
  if (win::node_graph_socket_card(node.kind)) {
    const auto rows = win::node_graph_socket_rows(document, node, owner);
    if (graph_has_target(node.kind)) return win::graph_output_type(node, rows.properties, socket, value);
    for (const auto& spec : rows.outputs)
      if (win::node_graph_output_socket(node, spec) == socket) return QString::fromUtf8(graph_socket_type_name(spec.type).data());
  }
  return win::graph_output_type(node, {}, socket, value);
}

QJsonObject graph_catalog(const QJsonObject& params) {
  const auto requested = strings(params, "kinds", kGraphCatalogKinds);
  const auto catalog = vecto::core::graph_catalog();
  for (const auto& kind : requested)
    if (std::ranges::none_of(catalog, [&](const GraphCatalogEntry& e) { return e.kind == kind; }))
      return {{"error", QJsonObject{{"code", "unknown_kind"}, {"message", text("No creatable node kind " + kind)}}}};
  QJsonArray kinds, presets;
  for (const auto& entry : catalog) {
    QJsonObject item{{"kind", text(entry.kind)}, {"type", text(entry.type)}, {"label", text(entry.label)},
        {"family", text(entry.family)}, {"category", text(graph_node_category(entry.node.kind))},
        {"inputs", static_cast<qint64>(graph_input_count(entry.node))},
        {"output", graph_node_type(entry.node.kind)->has_output},
        {"reference", takes_object_reference(entry.node)}};
    if (std::ranges::find(requested, entry.kind) != requested.end()) {
      QJsonArray ports, parameters;
      for (std::size_t port = 0; port < graph_input_count(entry.node); ++port)
        ports.append(QJsonObject{{"port", static_cast<qint64>(port)}, {"type", win::graph_input_type(entry.node, port)}});
      if (const auto type = graph_is_native(entry.node.kind) ? graph_native_type(entry.node) : nullptr)
        for (const auto& property : type->properties)
          parameters.append(QJsonObject{{"id", text(property.id)}, {"label", text(property.label)},
              {"initial", plain(property.initial)}, {"minimum", property.minimum}, {"maximum", property.maximum},
              {"choices", text(property.choices)}});
      item["ports"] = ports;
      item["parameters"] = parameters;
      // A Material node with several results: the output socket names a `connect` takes.
      if (graph_shader_named_outputs(entry.node.kind)) {
        QJsonArray outputs;
        for (const auto& output : graph_shader_outputs(entry.node.kind))
          outputs.append(QJsonObject{{"id", text(output.id)}, {"label", text(output.label)}, {"type", text(output.type)}});
        item["outputs"] = outputs;
      }
      if (graph_is_list(entry.node.kind)) {  // the list card's add menu: each item type and its settings
        QJsonArray types;
        for (const auto& kind : graph_list_item_types(entry.node.kind)) {
          QJsonArray settings;
          for (const auto& property : kind.properties) settings.append(text(property.id));
          types.append(QJsonObject{{"type", text(kind.id)}, {"label", text(kind.label)}, {"settings", settings}});
        }
        item["item_types"] = types;
      }
    }
    kinds.append(item);
  }
  for (const auto& preset : node_presets())
    presets.append(QJsonObject{{"id", text(preset.id)}, {"category", text(preset.category)}, {"name", text(preset.name)}});
  return {{"kinds", kinds}, {"presets", presets}, {"count", kinds.size()}};
}

QJsonObject describe_graphs(EditorServices& editor, const QJsonObject& params) {
  const auto targets = strings(params, "targets", kGraphTargets);
  std::vector<GraphRefSpec> refs;
  if (present(params, "graphs")) {
    if (!params.value("graphs").isArray()) throw Error("invalid_request", "graphs is an array of {owner, graph, path?}");
    const auto list = params.value("graphs").toArray();
    if (list.size() > static_cast<qsizetype>(kGraphTargets)) throw Error("limit_exceeded", "Describe at most 16 graphs");
    for (const auto& item : list) {
      if (!item.isObject()) throw Error("invalid_request", "graphs is an array of {owner, graph, path?}");
      const auto ref = item.toObject();
      refs.push_back({string(ref, "owner").toStdString(), string(ref, "graph").toStdString(), strings(ref, "path", 16)});
    }
  }
  const auto native = editor.automation.describe_graphs(targets, refs);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    QJsonArray refused;
    for (const auto& item : native.refused) {
      if (refused.size() == kReceiptRefusals) break;
      refused.append(QJsonObject{{"target", text(item.target)}, {"graph", text(item.property)}, {"code", text(item.code)}});
    }
    result["refused"] = refused;
    return result;
  }
  const auto& document = editor.session.document();
  const auto& evaluation = editor.node_graphs.graph_evaluation();
  QJsonArray described, graphs;
  for (const auto& target : native.targets) {
    QJsonArray list;
    for (const auto& graph : target.graphs) list.append(graph_json(document, evaluation, graph));
    // The object's outputs after stacking its graphs (procedural-materials.md 5), Main first.
    QJsonArray outputs;
    for (const auto& output : object_image_outputs(document, target.id))
      outputs.append(QJsonObject{{"name", text(output.name)}, {"graph", text(output.tag.text())},
                                 {"node", text(output.node.text())},
                                 {"interpretation", text(output.rgb ? std::string_view("data_rgb")
                                                                              : image_output_interpretation_name(output.interpretation))},
                                 {"main", output.main}});
    described.append(QJsonObject{{"id", text(target.id.text())}, {"graphs", list}, {"truncated", target.truncated},
                                 {"image_outputs", outputs}});
  }
  for (const auto& graph : native.graphs) graphs.append(graph_json(document, evaluation, graph));
  result["targets"] = described;
  result["graphs"] = graphs;
  return result;
}

}  // namespace vecto_desktop::automation
