#include "custom_property_codec.hpp"
#include "document_color_decode.hpp"
#include "preset_input_codec.hpp"
#include "serialization_json_value.hpp"
#include "vecto/core/custom_property.hpp"
#include "vecto/core/document.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace vecto::core {
namespace {
void text(std::ostream& out, std::string_view value) {
  out << '"';
  for (unsigned char c : value) {
    if (c == '"' || c == '\\') out << '\\' << char(c);
    else if (c < 32) { const char* hex = "0123456789abcdef"; out << "\\u00" << hex[c >> 4] << hex[c & 15]; }
    else out << char(c);
  }
  out << '"';
}
void value(std::ostream& out, const AnimationValue& v) {
  if (const auto* number = std::get_if<double>(&v)) out << *number;
  else if (const auto* flag = std::get_if<bool>(&v)) out << (*flag ? "true" : "false");
  else if (const auto* option = std::get_if<std::string>(&v)) text(out, *option);
  else if (const auto* color = std::get_if<Color>(&v)) text(out, color_serialized(*color));
  else out << "null";
}
std::optional<AnimationValue> read_value(CustomPropertyType type, const Json* json) {
  if (!json) return std::nullopt;
  switch (type) {
    case CustomPropertyType::number:
      if (json->kind == Json::Kind::number && std::isfinite(json->number)) return json->number;
      return std::nullopt;
    case CustomPropertyType::boolean:
      if (json->kind == Json::Kind::boolean) return json->boolean;
      return std::nullopt;
    case CustomPropertyType::choice:
    case CustomPropertyType::path:
      if (json->kind == Json::Kind::string) return json->string;
      return std::nullopt;
    case CustomPropertyType::color:
      if (json->kind != Json::Kind::string) return std::nullopt;
      if (const auto color = detail::decoded_document_color(json->string)) return *color;
      return std::nullopt;
  }
  return std::nullopt;
}
const Json* typed(const Json& object, std::string_view key, Json::Kind kind) {
  const auto* member = object.member(key);
  return member && member->kind == kind ? member : nullptr;
}
}  // namespace

std::string encode_custom_properties(const Document& document) {
  std::ostringstream out;
  out << std::setprecision(17) << '[';
  bool first_record = true;
  for (const auto& record : document.custom_properties.all()) {
    if (!first_record) out << ',';
    first_record = false;
    out << "{\"owner\":\"" << record.owner.text() << "\",\"properties\":[";
    for (std::size_t i = 0; i < record.properties.size(); ++i) {
      const auto& property = record.properties[i];
      if (i) out << ',';
      out << "{\"id\":\"" << property.id.text() << "\",\"name\":";
      text(out, property.name);
      out << ",\"type\":\"" << custom_property_type_name(property.type) << "\",\"value\":";
      value(out, property.value);
      out << ",\"neutral\":";
      value(out, property.neutral);
      if (property.type == CustomPropertyType::number)
        out << ",\"minimum\":" << property.minimum << ",\"maximum\":" << property.maximum << ",\"step\":" << property.step
            << ",\"decimals\":" << property.decimals;
      out << ",\"clamp_min\":" << (property.clamp_min ? "true" : "false")
          << ",\"clamp_max\":" << (property.clamp_max ? "true" : "false");
      if (property.type == CustomPropertyType::choice) {
        out << ",\"options\":[";
        for (std::size_t o = 0; o < property.options.size(); ++o) {
          if (o) out << ',';
          text(out, property.options[o]);
        }
        out << ']';
      }
      out << ",\"asset_interface\":" << (property.asset_interface ? "true" : "false");
      if (property.row) out << ",\"row\":\"" << property.row->text() << '"';
      if (!property.media_targets.empty()) {
        out << ",\"media_targets\":[";
        for (std::size_t m = 0; m < property.media_targets.size(); ++m) {
          if (m) out << ',';
          text(out, property.media_targets[m].text());
        }
        out << ']';
      }
      if (property.group) out << ",\"group\":\"" << property.group->text() << '"';
      if (!property.description.empty()) {
        out << ",\"description\":";
        text(out, property.description);
      }
      out << '}';
    }
    out << ']';
    if (!record.groups.empty()) {
      out << ",\"groups\":[";
      for (std::size_t g = 0; g < record.groups.size(); ++g) {
        if (g) out << ',';
        out << "{\"id\":\"" << record.groups[g].id.text() << "\",\"title\":";
        text(out, record.groups[g].title);
        out << ",\"collapsed\":" << (record.groups[g].collapsed ? "true" : "false")
            << ",\"asset_interface\":" << (record.groups[g].asset_interface ? "true" : "false")
            << ",\"show_any\":" << (record.groups[g].show_any ? "true" : "false") << ",\"show_when\":[";
        for (std::size_t c = 0; c < record.groups[g].show_when.size(); ++c) {
          if (c) out << ',';
          const auto& condition = record.groups[g].show_when[c];
          out << "{\"control\":\"" << condition.control.text() << "\",\"comparison\":" << int(condition.comparison) << ",\"value\":";
          value(out, condition.value);
          out << '}';
        }
        out << "]}";
      }
      out << ']';
    }
    out << ",\"presets\":";
    encode_preset_inputs(out, record.presets);
    out << '}';
  }
  out << ']';
  return out.str();
}

bool decode_custom_properties(Document& document, const Json& json, std::string& error) {
  error = "invalid custom properties";
  if (json.kind != Json::Kind::array) return false;
  for (const auto& encoded : json.array) {
    const auto* owner = encoded.kind == Json::Kind::object ? typed(encoded, "owner", Json::Kind::string) : nullptr;
    const auto* list = encoded.kind == Json::Kind::object ? typed(encoded, "properties", Json::Kind::array) : nullptr;
    if (!owner || !list || !is_uuid_v7(owner->string)) return false;
    std::vector<CustomProperty> properties;
    for (const auto& item : list->array) {
      if (item.kind != Json::Kind::object) return false;
      const auto* id = typed(item, "id", Json::Kind::string);
      const auto* name = typed(item, "name", Json::Kind::string);
      const auto* type_name = typed(item, "type", Json::Kind::string);
      const auto type = type_name ? parse_custom_property_type(type_name->string) : std::nullopt;
      if (!id || !name || !type || !is_uuid_v7(id->string)) return false;
      CustomProperty property;
      property.id = Uuid{id->string};
      property.name = name->string;
      property.type = *type;
      const auto stored = read_value(*type, item.member("value")), neutral = read_value(*type, item.member("neutral"));
      if (!stored || !neutral) return false;
      property.value = *stored;
      property.neutral = *neutral;
      if (*type == CustomPropertyType::number) {
        for (const auto& [key, member] : {std::pair{"minimum", &property.minimum}, std::pair{"maximum", &property.maximum},
                                          std::pair{"step", &property.step}, std::pair{"decimals", &property.decimals}}) {
          const auto* number = typed(item, key, Json::Kind::number);
          if (!number) return false;
          *member = number->number;
        }
      }
      for (const auto& [key, member] : {std::pair{"clamp_min", &property.clamp_min},
                                       std::pair{"clamp_max", &property.clamp_max}}) {
        if (const auto* flag = item.member(key)) {
          if (flag->kind != Json::Kind::boolean) return false;
          *member = flag->boolean;
        }
      }
      if (*type == CustomPropertyType::choice) {
        const auto* options = typed(item, "options", Json::Kind::array);
        if (!options) return false;
        for (const auto& option : options->array) {
          if (option.kind != Json::Kind::string) return false;
          property.options.push_back(option.string);
        }
      }
      if (const auto* asset = item.member("asset_interface")) {
        if (asset->kind != Json::Kind::boolean) return false;
        property.asset_interface = asset->boolean;
      }
      if (const auto* row = item.member("row")) {
        if (row->kind != Json::Kind::string || !is_uuid_v7(row->string)) return false;
        property.row = Uuid{row->string};
      }
      if (const auto* group = item.member("group")) {
        if (group->kind != Json::Kind::string || !is_uuid_v7(group->string)) return false;
        property.group = Uuid{group->string};
      }
      if (const auto* description = item.member("description")) {
        if (description->kind != Json::Kind::string) return false;
        property.description = description->string;
      }
      if (const auto* targets = item.member("media_targets")) {
        if (targets->kind != Json::Kind::array || targets->array.size() > 256) return false;
        for (const auto& target : targets->array) {
          if (target.kind != Json::Kind::string || !is_uuid_v7(target.string)) return false;
          property.media_targets.emplace_back(target.string);
        }
      }
      properties.push_back(std::move(property));
    }
    std::vector<CustomPropertyGroup> groups;
    if (const auto* group_list = encoded.member("groups")) {
      if (group_list->kind != Json::Kind::array) return false;
      for (const auto& item : group_list->array) {
        const auto* id = item.kind == Json::Kind::object ? typed(item, "id", Json::Kind::string) : nullptr;
        const auto* title = id ? typed(item, "title", Json::Kind::string) : nullptr;
        const auto* collapsed = title ? typed(item, "collapsed", Json::Kind::boolean) : nullptr;
        if (!collapsed || !is_uuid_v7(id->string)) return false;
        const auto* asset = item.member("asset_interface");
        if (asset && asset->kind != Json::Kind::boolean) return false;
        groups.push_back({Uuid{id->string}, title->string, collapsed->boolean, asset && asset->boolean});
        auto& group = groups.back();
        if (const auto* any = item.member("show_any")) {
          if (any->kind != Json::Kind::boolean) return false;
          group.show_any = any->boolean;
        }
        if (const auto* conditions = item.member("show_when")) {
          if (conditions->kind != Json::Kind::array || conditions->array.size() > 256) return false;
          for (const auto& condition : conditions->array) {
            const auto* control = typed(condition, "control", Json::Kind::string);
            const auto* comparison = typed(condition, "comparison", Json::Kind::number);
            if (!control || !is_uuid_v7(control->string) || !comparison || comparison->number < 0 || comparison->number > 5 || std::floor(comparison->number) != comparison->number) return false;
            const auto source = std::ranges::find(properties, Uuid{control->string}, &CustomProperty::id);
            if (source == properties.end()) return false;
            const auto expected = read_value(source->type, condition.member("value"));
            if (!expected) return false;
            group.show_when.push_back({source->id, static_cast<CustomPropertyComparison>(int(comparison->number)), *expected});
          }
        }
      }
    }
    std::vector<PresetPlacement> presets;
    if (!decode_preset_inputs(encoded.member("presets"), presets)) return false;
    if (!document.custom_properties.restore(Uuid{owner->string}, std::move(properties), std::move(groups), std::move(presets))) return false;
  }
  error.clear();
  return true;
}

}  // namespace vecto::core
