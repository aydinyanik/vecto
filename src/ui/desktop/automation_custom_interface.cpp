#include "automation_custom_interface.hpp"
#include "automation_protocol.hpp"
#include "automation_constraints.hpp"
#include "vecto/core/automation_constraints.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <algorithm>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
bool flag(const QJsonObject& object, const char* key) {
  if (!object.contains(key)) return false;
  if (!object.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean");
  return object.value(key).toBool();
}
std::optional<Uuid> id(const QJsonObject& object, const char* key) {
  if (!object.contains(key) || object.value(key).isNull()) return {};
  const auto name = string(object, key).toStdString();
  if (!is_uuid_v7(name)) throw Error("invalid_request", "Expected a UUID v7");
  return Uuid{name};
}
QJsonArray array(const QJsonObject& object, const char* key) {
  if (!object.contains(key)) return {};
  if (!object.value(key).isArray() || object.value(key).toArray().size() > 256)
    throw Error("invalid_request", "Interface lists contain at most 256 entries");
  return object.value(key).toArray();
}
AnimationValue neutral(const QJsonObject& object, CustomPropertyType type) {
  switch (type) {
    case CustomPropertyType::number: return number(object, "default");
    case CustomPropertyType::boolean:
      if (!object.value("default").isBool()) throw Error("invalid_request", "Checkbox default must be Boolean");
      return object.value("default").toBool();
    case CustomPropertyType::choice: return string(object, "default", 1024).toStdString();
    case CustomPropertyType::path: return string(object, "default", 4096).toStdString();
    case CustomPropertyType::color: {
      const auto color = parse_color_serialized(string(object, "default", 256).toStdString());
      if (!color) throw Error("invalid_request", "Color default must be a serialized Vecto color");
      return *color;
    }
  }
  throw Error("invalid_request", "Unknown control type");
}
QJsonValue plain(const AnimationValue& value) {
  if (const auto* number = std::get_if<double>(&value)) return *number;
  if (const auto* boolean = std::get_if<bool>(&value)) return *boolean;
  if (const auto* option = std::get_if<std::string>(&value)) return text(*option);
  if (const auto* color = std::get_if<Color>(&value)) return text(color_serialized(*color));
  return {};
}
vecto::application::SetupMapping mapping_request(const QJsonObject& object) {
  using namespace vecto::application;
  SetupMapping result;
  const auto mode = object.contains("mode") ? string(object, "mode") : QStringLiteral("direct");
  const QStringList modes{"direct", "remap", "curve", "per_option"};
  const int index = modes.indexOf(mode);
  if (index < 0) throw Error("invalid_request", "Mapping mode is direct, remap, curve or per_option");
  result.mode = static_cast<SetupMappingMode>(index);
  for (const auto& [key, member] : {std::pair{"input_min", &result.input_min}, {"input_max", &result.input_max}, {"output_min", &result.output_min}, {"output_max", &result.output_max}})
    if (object.contains(key)) *member = number(object, key);
  for (const auto& item : array(object, "curve")) {
    if (!item.isObject()) throw Error("invalid_request", "Curve points must be objects");
    const auto point = item.toObject();
    const auto component = [&](const char* name) { return point.contains(name) ? number(point, name) : 0.; };
    result.curve.push_back({id(point, "id").value_or(make_uuid_v7()), number(point, "position"), number(point, "value"),
        {component("in_x"), component("in_y")}, {component("out_x"), component("out_y")}, point.contains("linked") ? flag(point, "linked") : true});
  }
  for (const auto& item : array(object, "options")) {
    if (!item.isDouble() || !std::isfinite(item.toDouble())) throw Error("invalid_request", "Option mappings must be finite numbers");
    result.options.push_back(item.toDouble());
  }
  return result;
}
QJsonObject mapping_json(const vecto::application::SetupMapping& mapping) {
  const QStringList modes{"direct", "remap", "curve", "per_option"};
  QJsonArray curve, options;
  for (const auto& point : mapping.curve) curve.append(QJsonObject{{"id", text(point.id.text())}, {"position", point.position}, {"value", point.value},
      {"in_x", point.in_handle.x}, {"in_y", point.in_handle.y}, {"out_x", point.out_handle.x}, {"out_y", point.out_handle.y}, {"linked", point.tangents_linked}});
  for (double option : mapping.options) options.append(option);
  return {{"mode", modes[int(mapping.mode)]}, {"input_min", mapping.input_min}, {"input_max", mapping.input_max},
          {"output_min", mapping.output_min}, {"output_max", mapping.output_max}, {"curve", curve}, {"options", options}};
}

}

vecto::application::SetupInterface custom_interface_request(const QJsonObject& object, bool asset_interface) {
  vecto::application::SetupInterface result;
  for (const auto& item : array(object, "groups")) {
    if (!item.isObject()) throw Error("invalid_request", "A group must be an object");
    const auto group = item.toObject();
    result.groups.push_back({id(group, "id").value_or(make_uuid_v7()),
        string(group, "title", 256).toStdString(), flag(group, "collapsed"), asset_interface});
  }
  for (const auto& item : array(object, "controls")) {
    if (!item.isObject()) throw Error("invalid_request", "A control must be an object");
    const auto control = item.toObject();
    const auto type = parse_custom_property_type(string(control, "type").toStdString());
    if (!type) throw Error("invalid_request", "Control type is number, boolean, choice, color or path");
    auto property = make_custom_property(*type, string(control, "name", 256).toStdString());
    if (const auto identifier = id(control, "id")) property.id = *identifier;
    property.asset_interface = asset_interface;
    if (control.contains("clamp_min")) property.clamp_min = flag(control, "clamp_min");
    if (control.contains("clamp_max")) property.clamp_max = flag(control, "clamp_max");
    property.group = id(control, "group");
    property.row = id(control, "row");
    for (const auto& target : array(control, "media_targets")) {
      if (!target.isString() || !is_uuid_v7(target.toString().toStdString()))
        throw Error("invalid_request", "Media targets must be object UUIDs");
      property.media_targets.emplace_back(target.toString().toStdString());
    }
    if (control.contains("description")) property.description = string(control, "description", 4096).toStdString();
    for (const auto& [key, member] : {std::pair{"minimum", &property.minimum}, {"maximum", &property.maximum},
                                    std::pair{"step", &property.step}, {"decimals", &property.decimals}})
      if (control.contains(key)) *member = number(control, key);
    if (*type == CustomPropertyType::choice) {
      property.options.clear();
      for (const auto& option : array(control, "options")) {
        if (!option.isString()) throw Error("invalid_request", "Dropdown options must be strings");
        property.options.push_back(option.toString().toStdString());
      }
    }
    property.value = property.neutral = neutral(control, *type);
    if (!valid_custom_property(property)) throw Error("invalid_request", "Invalid control definition");
    result.widgets.push_back({std::move(property), {}});
    auto& widget = result.widgets.back();
    for (const auto& target : array(control, "targets")) {
      if (!target.isObject()) throw Error("invalid_request", "A target must be an object");
      const auto item = target.toObject(); const auto owner = id(item, "object");
      if (!owner) throw Error("invalid_request", "A target needs an object UUID");
      widget.targets.push_back({*owner, string(item, "property", 512).toStdString()});
      widget.mappings.push_back(item.contains("mapping") ? mapping_request(automation::object(item, "mapping")) : vecto::application::SetupMapping{});
    }
  }
  const auto requested_groups = array(object, "groups");
  for (qsizetype index = 0; index < requested_groups.size(); ++index) {
    auto& group = result.groups[std::size_t(index)]; const auto requested = requested_groups[index].toObject();
    group.show_any = flag(requested, "show_any");
    for (const auto& item : array(requested, "show_when")) {
      if (!item.isObject()) throw Error("invalid_request", "A condition must be an object");
      const auto condition = item.toObject(); const auto control = id(condition, "control");
      const auto source = control ? std::ranges::find_if(result.widgets, [&](const auto& w) { return w.property.id == *control; }) : result.widgets.end();
      if (source == result.widgets.end()) throw Error("invalid_request", "Condition control is missing");
      const QStringList comparisons{"equal", "not_equal", "less", "less_equal", "greater", "greater_equal"};
      const int comparison = comparisons.indexOf(condition.contains("comparison") ? string(condition, "comparison") : QStringLiteral("equal"));
      if (comparison < 0) throw Error("invalid_request", "Unknown condition comparison");
      auto value = condition; value["default"] = condition.value("value");
      group.show_when.push_back({*control, static_cast<CustomPropertyComparison>(comparison), neutral(value, source->property.type)});
    }
  }
  return result;
}

QJsonObject custom_interface_json(const vecto::application::SetupInterface& interface) {
  QJsonArray groups, controls;
  for (const auto& group : interface.groups) {
    QJsonArray conditions; const QStringList comparisons{"equal", "not_equal", "less", "less_equal", "greater", "greater_equal"};
    for (const auto& condition : group.show_when) conditions.append(QJsonObject{{"control", text(condition.control.text())},
        {"comparison", comparisons[int(condition.comparison)]}, {"value", plain(condition.value)}});
    groups.append(QJsonObject{{"id", text(group.id.text())}, {"title", text(group.title)}, {"collapsed", group.collapsed},
        {"show_any", group.show_any}, {"show_when", conditions}});
  }
  for (const auto& widget : interface.widgets) {
    const auto& p = widget.property;
    QJsonArray options, media_targets;
    for (const auto& option : p.options) options.append(text(option));
    for (const auto& target : p.media_targets) media_targets.append(text(target.text()));
    controls.append(QJsonObject{{"id", text(p.id.text())}, {"name", text(p.name)},
        {"type", text(custom_property_type_name(p.type))}, {"default", plain(p.neutral)}, {"value", plain(p.value)},
        {"property", text(custom_property_address(p))}, {"media_targets", media_targets},
        {"animatable", p.type != CustomPropertyType::path}, {"minimum", p.minimum}, {"maximum", p.maximum},
        {"step", p.step}, {"decimals", p.decimals}, {"clamp_min", p.clamp_min}, {"clamp_max", p.clamp_max}, {"options", options}, {"description", text(p.description)},
        {"group", p.group ? QJsonValue(text(p.group->text())) : QJsonValue()},
        {"row", p.row ? QJsonValue(text(p.row->text())) : QJsonValue()}});
    QJsonArray targets;
    for (std::size_t i = 0; i < widget.targets.size(); ++i) targets.append(QJsonObject{{"object", text(widget.targets[i].owner.text())},
        {"property", text(widget.targets[i].property)}, {"mapping", mapping_json(i < widget.mappings.size() ? widget.mappings[i] : vecto::application::SetupMapping{})}});
    auto encoded = controls.last().toObject(); encoded["targets"] = targets; controls[controls.size() - 1] = encoded;
  }
  return {{"groups", groups}, {"controls", controls}};
}

QJsonObject describe_custom_interface(EditorServices& editor, const QJsonObject& params) {
  const auto targets = rig_ids(params, "targets", 64);
  if (targets.empty()) throw Error("invalid_request", "Name at least one target");
  const bool asset = flag(params, "asset_interface");
  const auto& document = editor.session.document();
  QJsonArray result;
  for (const auto& target : targets) {
    const auto& order = document.visible_order();
    const auto found = std::ranges::find_if(order, [&](const auto& owner) { return owner.text() == target; });
    if (found == order.end()) throw Error("not_found", "An interface target does not exist");
    vecto::application::SetupInterface interface;
    if (const auto* record = document.custom_properties.of(*found)) {
      for (const auto& property : record->properties)
        if (property.asset_interface == asset) interface.widgets.push_back({property, {}});
      for (const auto& group : record->groups)
        if (group.asset_interface == asset) interface.groups.push_back(group);
    }
    auto item = custom_interface_json(interface);
    item["target"] = text(target);
    result.append(item);
  }
  return {{"state", state(editor.automation.state())}, {"interfaces", result}};
}

QJsonObject edit_custom_interface(EditorServices& editor, const QJsonObject& params) {
  const bool asset = flag(params, "asset_interface");
  const auto interface = custom_interface_request(object(params, "interface"), asset);
  std::vector<CustomProperty> properties;
  for (const auto& widget : interface.widgets) properties.push_back(widget.property);
  const auto native = editor.automation.edit_custom_interface(
      state(object(params, "expected"), editor.automation.state()), rig_ids(params, "targets", 64),
      properties, interface.groups, asset);
  if (native.refusal) throw Error(text(native.refusal->code), native.refusal->message.c_str());
  return {{"state", state(native.state)}, {"status", "committed"}, {"committed", native.committed},
      {"history", QJsonObject{{"recorded", native.history_recorded}, {"label", text(native.label)}, {"stack", "document_undo"}}}};
}
}
