#include "automation_graphs.hpp"
#include "automation_appearance.hpp"
#include "automation_protocol.hpp"
#include "../windows/node_graph_port_types.hpp"
#include "../windows/node_graph_node.hpp"
#include "../windows/node_graph_preferences.hpp"
#include "../windows/material_texture_source.hpp"
#include "vecto/core/data_json.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/automation_graphs.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QJsonArray>
#include <array>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

// API-020: `graph_edit` request parsing and receipts; connections are checked with the graph canvas's port-type
// rule before the native command commits them (docs/slices/API-020-graphs.md).
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;
constexpr std::array kKinds{"add_graph", "apply_preset", "remove_graph", "move_graph", "transfer_graph",
    "instance_graph", "make_graph_unique", "add_node", "rename_node", "set_settings_on_card",
    "set_image_output", "set_graph_output", "set_image_source", "set_reference", "add_material_channel", "move_image_output",
    "delete_nodes", "duplicate_nodes",
    "make_nodes_unique", "arrange_nodes", "group_nodes", "ungroup_nodes", "add_group", "expose_input", "expose_output", "add_list_item",
    "remove_list_item", "move_list_item", "set_gradient", "set_texture_source",
    "calculate_texture_frames", "reload_texture", "connect", "disconnect", "set_values", "link", "link_source", "link_source_property", "link_mode", "link_reset", "unlink", "link_reverse", "link_data"};
constexpr std::array kModes{"replace", "add", "multiply"};

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto value = string(o, key, 32);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", ("Unknown enumeration token for " + key.toStdString()).c_str());
}
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
QJsonArray array(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!present(o, key)) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", (key.toStdString() + " is an array").c_str());
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", ("Too many entries in " + key.toStdString()).c_str());
  return items;
}
std::vector<std::string> strings(const QJsonObject& o, const QString& key, std::size_t limit) {
  std::vector<std::string> result;
  for (const auto& item : array(o, key, limit)) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
QJsonObject entry(const QJsonValue& item, const char* shape) {
  if (!item.isObject()) throw Error("invalid_request", shape);
  return item.toObject();
}
// link_data: {source (id or name), column, column_position?, row_by?, row?, key_column?, key?, path?,
// interpolate?, factorize?, remap?, rows? ("same", "one_per_object" or "per_clone": Fixed Row off,
// one row per clone through a Data Source Field)}.
std::size_t index(const QJsonObject& o, const QString& key);
void data_link_of(const QJsonObject& o, const Document& document, GraphEditRequest& request) {
  auto& settings = request.data_link;
  const auto source = string(o, "source", 256).toStdString();
  for (const auto& record : document.data.sources())
    if (record.id.text() == source || record.name == source) settings.source = record.id;
  if (settings.source.empty()) throw Error("not_found", ("No Data Source " + source).c_str());
  const auto column = [&](const char* title, const char* position, GraphDataColumn& out) {
    if (present(o, title)) out.title = string(o, title, 1024).toStdString();
    if (present(o, position)) out.position = static_cast<std::int32_t>(index(o, position));
  };
  column("column", "column_position", settings.column);
  column("key_column", "key_column_position", settings.key_column);
  if (present(o, "row_by")) {
    const auto mode = string(o, "row_by", 16);
    if (mode != "index" && mode != "key" && mode != "path") throw Error("invalid_request", "row_by is index, key or path");
    settings.row_by = mode == "key" ? DataRowMode::key : mode == "path" ? DataRowMode::path : DataRowMode::index;
  }
  if (present(o, "row")) settings.row = number(o, "row");
  if (present(o, "key")) settings.key = string(o, "key", 65536).toStdString();
  if (present(o, "path")) settings.path = string(o, "path", static_cast<int>(kDataJsonMaxPath)).toStdString();
  if (present(o, "interpolate")) settings.interpolate = o.value("interpolate").toBool();
  if (present(o, "factorize")) settings.factorize = o.value("factorize").toBool();
  if (present(o, "remap")) settings.remap = o.value("remap").toBool();
  if (present(o, "rows")) {
    const auto rows = string(o, "rows", 32);
    if (rows != "same" && rows != "one_per_object" && rows != "per_clone")
      throw Error("invalid_request", "rows is same, one_per_object or per_clone");
    request.data_rows_per_object = rows == "one_per_object";
    request.data_rows_per_clone = rows == "per_clone";
  }
}
GraphRefSpec ref(const QJsonObject& o) {
  return {string(o, "owner").toStdString(), string(o, "graph").toStdString(), strings(o, "path", 16)};
}
std::size_t index(const QJsonObject& o, const QString& key) {
  const auto at = number(o, key);
  if (at < 0 || at > 1e6 || std::floor(at) != at) throw Error("invalid_request", (key.toStdString() + " is a nonnegative integer").c_str());
  return static_cast<std::size_t>(at);
}
Point point(const QJsonObject& o, const QString& key) {
  const auto p = object(o, key);
  const Point result{number(p, "x"), number(p, "y")};
  if (!std::isfinite(result.x) || !std::isfinite(result.y) || std::abs(result.x) > 1e6 || std::abs(result.y) > 1e6)
    throw Error("invalid_request", (key.toStdString() + " is a finite {x, y}").c_str());
  return result;
}
AnimationValue graph_value(const QJsonValue& v) {
  if (v.isBool()) return v.toBool();
  if (v.isDouble() && std::isfinite(v.toDouble())) return v.toDouble();
  if (v.isString() && v.toString().toUtf8().size() <= 65536) return v.toString().toStdString();
  if (v.isObject()) return protocol_color(v);
  throw Error("invalid_request", "value is a number, Boolean, text or colour object");
}
QJsonArray ids(const std::vector<Uuid>& list) {
  QJsonArray result;
  for (const auto& id : list) result.append(text(id.text()));
  return result;
}
}  // namespace

bool graph_method(const QString& method) { return method == "graph_edit"; }

QJsonObject graph_mutation(const QJsonObject& params, EditorServices& editor) {
  GraphEditRequest request;
  const auto kind = string(params, "kind", 32);
  request.kind = static_cast<GraphEditKind>(token(params, "kind", kKinds));
  request.targets = strings(params, "targets", kGraphTargets);
  for (const auto& item : array(params, "addresses", kGraphValueTargets)) {
    const auto spec = entry(item, "addresses is an array of {target, property}");
    request.addresses.push_back({string(spec, "target").toStdString(), string(spec, "property", 512).toStdString()});
  }
  if (present(params, "graph")) request.graphs.push_back(ref(object(params, "graph")));
  for (const auto& item : array(params, "graphs", kGraphTargets))
    request.graphs.push_back(ref(entry(item, "graphs is an array of {owner, graph, path?}")));
  request.nodes = strings(params, "nodes", kGraphEditNodes);
  for (const auto& item : array(params, "connections", kGraphConnections)) {
    const auto spec = entry(item, "connections is an array of {node, port|property, source?, socket?}");
    GraphConnectionSpec connection{string(spec, "node").toStdString(), std::nullopt, {}, {}, {}};
    if (present(spec, "port")) connection.port = index(spec, "port");
    if (present(spec, "property")) connection.property = string(spec, "property", 256).toStdString();
    if (present(spec, "source")) connection.source = string(spec, "source").toStdString();
    if (present(spec, "socket")) connection.socket = string(spec, "socket", 256).toStdString();
    request.connections.push_back(std::move(connection));
  }
  if (present(params, "node_kind")) request.kind_id = string(params, "node_kind", 64).toStdString();
  if (present(params, "type")) request.type = string(params, "type", 64).toStdString();
  if (present(params, "name")) request.name = string(params, "name", static_cast<int>(kGraphNameBytes) + 1).toStdString();
  if (present(params, "preset")) request.preset = string(params, "preset", 64).toStdString();
  if (present(params, "destination")) request.destination = string(params, "destination").toStdString();
  if (present(params, "definition")) request.destination = string(params, "definition").toStdString();
  if (present(params, "socket")) request.socket = string(params, "socket", 256).toStdString();
  if (present(params, "item")) request.item = string(params, "item", 64).toStdString();
  if (present(params, "property")) request.property = string(params, "property", 512).toStdString();
  if (params.contains("source")) request.source = present(params, "source") ? string(params, "source").toStdString() : std::string{};
  if (present(params, "position")) request.position = point(params, "position");
  if (present(params, "offset")) request.position = point(params, "offset");
  if (present(params, "index")) request.index = index(params, "index");
  if (present(params, "port")) request.index = index(params, "port");
  if (params.contains("value")) request.value = graph_value(params.value("value"));
  if (present(params, "data")) data_link_of(object(params, "data"), editor.session.document(), request);
  // set_gradient (shader-graph.md 12): {id?, offset, color, interpolation?, midpoint?}, the
  // shape `particle set_gradient` takes; colors parse like graph values.
  for (const auto& item : array(params, "stops", 64)) {
    const auto stop = entry(item, "stops is an array of {id?, offset, color}");
    ParticleGradientStop value;
    if (present(stop, "id")) value.id = string(stop, "id").toStdString();
    value.offset = number(stop, "offset");
    const auto color = graph_value(stop.value("color"));
    if (!std::holds_alternative<Color>(color)) throw Error("invalid_request", "A stop's color is a color value");
    value.color = std::get<Color>(color);
    GradientStop shape;
    read_gradient_stop_shape(stop, shape);
    value.interpolation = shape.interpolation;
    value.midpoint = shape.midpoint;
    request.stops.push_back(std::move(value));
  }
  if (present(params, "mode")) request.mode = static_cast<PropertyLinkMode>(token(params, "mode", kModes));
  if (present(params, "interpretation")) request.interpretation = string(params, "interpretation", 16).toStdString();
  if (params.contains("attribute")) request.attribute = string(params, "attribute", 4096).toStdString();
  // set_reference: `object` (an ID, or null for no object) or `relative_path`.
  if (params.contains("object"))
    request.reference_object = present(params, "object") ? string(params, "object").toStdString() : std::string{};
  if (present(params, "relative_path")) request.reference_path = string(params, "relative_path", 4096).toStdString();
  if (present(params, "main")) {
    if (!params.value("main").isBool()) throw Error("invalid_request", "main is a Boolean");
    request.main = params.value("main").toBool();
  }
  if (present(params, "normal")) request.normal = string(params, "normal", 16).toStdString();
  // set_texture_source: {texture_kind, target?, channel?}.
  if (present(params, "texture_kind")) request.texture_kind = string(params, "texture_kind", 32).toStdString();
  if (present(params, "target")) request.texture_target = string(params, "target", 64).toStdString();
  if (present(params, "channel")) request.texture_channel = string(params, "channel", 64).toStdString();
  if (present(params, "texture")) {
    // An embedded glTF texture's index in its reference's file (texture_kind "imported").
    const auto index = number(params, "texture");
    if (index < 0 || index > 1e9 || std::floor(index) != index) throw Error("invalid_request", "texture is a texture index");
    request.texture_index = static_cast<std::uint32_t>(index);
  }
  // A file for an Image Texture: read and checked here, stored linked unless storage is "embedded".
  if (present(params, "path")) {
    const auto storage = present(params, "storage") ? string(params, "storage", 16).toStdString() : std::string("linked");
    if (storage != "linked" && storage != "embedded") throw Error("invalid_request", "storage is linked or embedded");
    try {
      request.texture_file = std::make_shared<const ImageIntent>(
          vecto::ui::windows::prepare_material_texture(string(params, "path", 4096).toStdString(), storage == "embedded"));
    } catch (const std::exception& error) {
      throw Error("invalid_source", error.what());
    }
  }
  request.prepare_texture = [](const std::string& path, bool embedded) {
    return vecto::ui::windows::prepare_material_texture(path, embedded);
  };
  if (present(params, "precision")) {
    const auto bits = number(params, "precision");
    if (bits != 8 && bits != 16) throw Error("invalid_request", "precision is 8 or 16");
    request.precision = static_cast<int>(bits);
  }
  for (const auto* flag : {"component_only", "copy", "instance"})
    if (present(params, flag)) request.flag = params.value(flag).toBool();
  const auto& evaluation = editor.node_graphs.graph_evaluation();
  request.accepts = [&evaluation](const Document& document, const Uuid& owner, const PropertyGraphNode& node,
                                  std::size_t port, const PropertyGraphNode& source,
                                  std::string_view socket) -> std::optional<std::string> {
    std::optional<GraphValue> value;
    for (const auto& item : evaluation.order)
      if (item.node == source.id && item.socket.empty() && item.graph.owner == owner) { value = item.value; break; }
    const auto input = graph_port_input_type(document, owner, node, port);
    const auto output = graph_port_output_type(document, owner, source, socket, socket.empty() ? value : std::nullopt);
    // A wire touching a Material graph node converts value types (shader-graph.md 5.1), as does one
    // into a Material Noise's Vector3 Position, Offset, Rotation or Scale socket.
    const bool shader = graph_is_shader(node.kind) || graph_is_shader(source.kind) ||
        (node.kind == PropertyGraphNodeKind::noise && input == QStringLiteral("Vector3"));
    if (shader ? vecto::ui::windows::graph_port_accepts_shader(input, output)
               : vecto::ui::windows::graph_port_accepts(input, output)) return std::nullopt;
    return "A " + output.toStdString() + " output cannot feed a " + input.toStdString() + " input";
  };
  // Arrange: the editor's grid setting, and card sizes estimated from the node kind
  // (painted cards: 220 wide, property Read/Write cards 330).
  request.arrange.snap = vecto::ui::windows::node_graph_preferences().snap_to_grid();
  request.extent = [](const PropertyGraphNode& node) {
    const double width = graph_has_target(node.kind) ? 330 : 220;
    return GraphNodeExtent{width, vecto::ui::windows::NodeGraphNode::bodyHeight(node.kind)};
  };
  const auto native = editor.automation.edit_graphs(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    QJsonArray refused;
    for (const auto& item : native.refused) {
      if (refused.size() == kReceiptRefusals) break;
      QJsonObject value{{"target", text(item.target)}, {"code", text(item.code)}};
      if (!item.property.empty()) value["property"] = text(item.property);
      refused.append(value);
    }
    result["refused"] = refused;
    result["refused_count"] = static_cast<int>(native.refused.size());
    return result;
  }
  result["status"] = native.history_recorded ? "committed" : "unchanged";
  result["committed"] = true;
  result["kind"] = kind;
  result["created"] = ids(native.created);
  result["selection"] = ids(native.selection);
  result["message"] = text(native.message);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}

}  // namespace vecto_desktop::automation
