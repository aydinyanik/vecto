#include "automation_fx_graph.hpp"

#include "automation_appearance.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_fx_graph.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QJsonArray>

#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr std::array kEditKinds{"add_node", "connect", "disconnect", "remove_node", "move_node", "duplicate_node",
                                "add_value_node", "drive", "undrive", "expose", "set_value", "group", "ungroup",
                                "set_settings_on_card"};

EffectRef graph_ref(const QJsonObject& params) {
  if (!params.value("graph").isObject()) throw Error("invalid_request", "graph is the FX Graph's {style, effect}");
  const auto o = params.value("graph").toObject();
  return {string(o, "style").toStdString(), string(o, "effect").toStdString()};
}

Point position(const QJsonObject& params) {
  if (!params.value("position").isArray()) return {};
  const auto pair = params.value("position").toArray();
  if (pair.size() != 2 || !pair[0].isDouble() || !pair[1].isDouble() || !std::isfinite(pair[0].toDouble()) ||
      !std::isfinite(pair[1].toDouble()) || std::abs(pair[0].toDouble()) > 1e6 || std::abs(pair[1].toDouble()) > 1e6)
    throw Error("invalid_request", "position is [x, y] in editor units");
  return {pair[0].toDouble(), pair[1].toDouble()};
}

std::size_t port(const QJsonObject& params) {
  const auto value = params.contains("port") ? number(params, "port") : 0.;
  // The node's input count bounds it natively (image inputs, a value node's inputs).
  if (value < 0 || value > 255 || std::floor(value) != value) throw Error("invalid_request", "port is a node input index (0-255)");
  return static_cast<std::size_t>(value);
}

QString node_kind(PropertyGraphNodeKind kind) {
  return text(graph_node_type(kind)->id);
}

// A control's value: on/off, whole number and mode controls too, which the shared encoder lacks.
QJsonObject control_value(const AnimationValue& v) {
  if (const auto* flag = std::get_if<bool>(&v)) return {{"type", "boolean"}, {"value", *flag}};
  if (const auto* whole = std::get_if<std::int64_t>(&v))
    return {{"type", "number"}, {"value", static_cast<double>(*whole)}, {"integer", true}};
  if (const auto* token = std::get_if<std::string>(&v)) return {{"type", "token"}, {"value", text(*token)}};
  return value(v);
}

// A value node setting or control value: a number, Boolean, text or colour object.
AnimationValue setting_value(const QJsonValue& v) {
  if (v.isBool()) return v.toBool();
  if (v.isDouble() && std::isfinite(v.toDouble())) return v.toDouble();
  if (v.isString() && v.toString().toUtf8().size() <= 65536) return v.toString().toStdString();
  if (v.isObject()) return protocol_color(v);
  throw Error("invalid_request", "value is a number, Boolean, text or colour object");
}
}  // namespace

QJsonObject describe_fx_graph(EditorServices& editor, const QJsonObject& params) {
  const auto native = editor.automation.describe_fx_graph(graph_ref(params));
  QJsonObject result{{"state", state(editor.automation.state())}, {"consistency", "authored_base_values"}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    return result;
  }
  result["definition"] = text(native.definition.text());
  result["graph"] = text(native.graph.text());
  QJsonArray nodes;
  for (const auto& node : native.nodes) {
    QJsonObject item{{"id", text(node.id.text())}, {"kind", node_kind(node.kind)},
                     {"position", QJsonArray{node.position.x, node.position.y}},
                     {"settings_on_card", node.settings_on_card}};
    if (node.effect) item["effect"] = text(effect_type_name(*node.effect));
    QJsonArray inputs;
    const auto member = node.effect.value_or(EffectType::unknown);
    const auto sides = fx_graph_side_inputs(member);
    for (std::size_t index = 0; index < node.inputs.size(); ++index) {
      const auto& [source, output] = node.inputs[index];
      // A value node's inputs are values, named as its card names them.
      auto name = std::string(fx_graph_value_node(node.kind) ? graph_input_label(node.kind, index)
                                                             : fx_graph_input_name(node.kind, index, member));
      if (name.empty()) name = "Input " + std::to_string(index + 1);
      QJsonObject input{{"port", static_cast<int>(index)},
                        {"name", text(name)},
                        {"source", source ? QJsonValue(text(source->text())) : QJsonValue()}};
      if (!output.empty()) input["output"] = text(output);
      // A side input: the picker property its wired image replaces.
      if (index > 0 && index <= sides.size()) input["overrides"] = text(sides[index - 1].property);
      // The Mask input: its settings are the node's mask.* properties.
      if (index == fx_graph_mask_port(node.kind, member)) input["mask"] = true;
      inputs.append(input);
    }
    item["inputs"] = inputs;
    if (!node.parameters.empty()) {
      QJsonArray parameters;
      for (const auto& parameter : node.parameters) {
        QJsonObject driven{{"field", text(parameter.field)},
                           {"source", parameter.source ? QJsonValue(text(parameter.source->text())) : QJsonValue()}};
        if (!parameter.output.empty()) driven["output"] = text(parameter.output);
        parameters.append(driven);
      }
      item["parameters"] = parameters;
    }
    nodes.append(item);
  }
  result["nodes"] = nodes;
  result["input_node"] = text(native.input.text());
  QJsonArray controls;
  for (const auto& control : native.controls) {
    QJsonObject item{{"id", text(control.socket.id.text())},
                     {"name", text(control.socket.name)},
                     {"type", text(graph_socket_type_name(control.socket.type))},
                     {"value", control_value(control.value)},
                     {"minimum", control.socket.minimum},
                     {"maximum", control.socket.maximum},
                     {"property", text("socket." + control.socket.id.text())}};
    // A Mode control lists the mode tokens it takes.
    if (control.socket.type == vecto::core::GraphSocketType::enumeration)
      item["choices"] = QJsonArray::fromStringList(QString::fromStdString(control.socket.choices).split('|'));
    controls.append(item);
  }
  result["controls"] = controls;
  QJsonArray groups;
  for (const auto& group : native.groups) {
    QJsonArray members;
    for (const auto& id : group.nodes) members.append(text(id.text()));
    groups.append(QJsonObject{{"id", text(group.id.text())},
                              {"name", text(group.name)},
                              {"parent", group.parent.empty() ? QJsonValue() : QJsonValue(text(group.parent.text()))},
                              {"position", QJsonArray{group.position.x, group.position.y}},
                              {"nodes", members}});
  }
  result["groups"] = groups;
  return result;
}

bool fx_graph_method(const QString& method) {
  return method == "fx_graph_edit";
}

QJsonObject fx_graph_mutation(const QJsonObject& params, EditorServices& editor) {
  FxGraphEditRequest request;
  const auto kind = string(params, "kind");
  std::size_t token = 0;
  while (token < kEditKinds.size() && kind != QLatin1String(kEditKinds[token])) ++token;
  if (token == kEditKinds.size())
    throw Error("invalid_request", "kind is add_node, connect, disconnect, remove_node, move_node, duplicate_node, "
                                   "add_value_node, drive, undrive, expose, set_value, group, ungroup or "
                                   "set_settings_on_card");
  request.kind = static_cast<FxGraphEditKind>(token);
  request.graph = graph_ref(params);
  switch (request.kind) {
    case FxGraphEditKind::add_node: {
      const auto name = string(params, "effect_kind", 64).toStdString();
      request.type = parse_effect_type(name);
      if (request.type == EffectType::unknown) throw Error("invalid_request", "effect_kind is an FX kind from the catalog, or merge");
      request.position = position(params);
      break;
    }
    case FxGraphEditKind::connect:
      request.node = string(params, "node").toStdString();
      request.port = port(params);
      request.source = string(params, "source").toStdString();
      if (params.contains("output") && !params.value("output").isNull()) request.output = string(params, "output", 128).toStdString();
      break;
    case FxGraphEditKind::disconnect:
      request.node = string(params, "node").toStdString();
      request.port = port(params);
      break;
    case FxGraphEditKind::remove_node:
      request.node = string(params, "node").toStdString();
      break;
    case FxGraphEditKind::move_node:
    case FxGraphEditKind::duplicate_node:
      request.node = string(params, "node").toStdString();
      request.position = position(params);
      break;
    case FxGraphEditKind::add_value_node:
      request.value_kind = string(params, "value_kind", 64).toStdString();
      request.position = position(params);
      break;
    case FxGraphEditKind::drive:
      request.node = string(params, "node").toStdString();
      request.field = string(params, "field", 256).toStdString();
      request.source = string(params, "source").toStdString();
      if (params.contains("output") && !params.value("output").isNull()) request.output = string(params, "output", 128).toStdString();
      break;
    case FxGraphEditKind::undrive:
      request.node = string(params, "node").toStdString();
      request.field = string(params, "field", 256).toStdString();
      break;
    case FxGraphEditKind::expose:
      request.node = string(params, "node").toStdString();
      // A value node's input is exposed by its port, an FX parameter by its field.
      if (params.contains("port") && !params.value("port").isNull()) request.port = port(params);
      else request.field = string(params, "field", 256).toStdString();
      if (params.contains("name") && !params.value("name").isNull()) request.name = string(params, "name", 128).toStdString();
      break;
    case FxGraphEditKind::set_value:
      request.node = string(params, "node").toStdString();
      request.field = string(params, "field", 256).toStdString();
      request.value = setting_value(params.value("value"));
      break;
    case FxGraphEditKind::set_settings_on_card:
      request.node = string(params, "node").toStdString();
      if (!params.value("value").isBool()) throw Error("invalid_request", "value is a Boolean");
      request.value = params.value("value").toBool();
      break;
    case FxGraphEditKind::group:
    case FxGraphEditKind::ungroup: {
      // Node groups (section 18): the nodes (and groups) to group, or the groups to ungroup.
      if (!params.value("nodes").isArray()) throw Error("invalid_request", "nodes is a list of node or group ids");
      const auto list = params.value("nodes").toArray();
      if (list.isEmpty() || list.size() > 256) throw Error("invalid_request", "nodes names 1 to 256 ids");
      for (const auto& item : list) {
        if (!item.isString()) throw Error("invalid_request", "nodes is a list of node or group ids");
        request.nodes.push_back(item.toString().toStdString());
      }
      if (params.contains("name") && !params.value("name").isNull()) request.name = string(params, "name", 128).toStdString();
      break;
    }
  }
  const auto native = editor.automation.edit_fx_graph(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    return result;
  }
  QJsonArray created;
  for (const auto& id : native.created) created.append(text(id.text()));
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = kind;
  result["created"] = created;
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
