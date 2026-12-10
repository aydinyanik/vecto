#include "rig_pose_codec.hpp"
#include "document_color_decode.hpp"
#include "character_definition_codec.hpp"
#include "character_template_codec.hpp"
#include "serialization_json_value.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_symmetry.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <unordered_set>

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
  else if (const auto* integer = std::get_if<std::int64_t>(&v)) out << *integer;
  else if (const auto* flag = std::get_if<bool>(&v)) out << (*flag ? "true" : "false");
  else if (const auto* string = std::get_if<std::string>(&v)) text(out, *string);
  else if (const auto* color = std::get_if<Color>(&v)) text(out, color_serialized(*color));
}
void values(std::ostream& out, const std::vector<RigPoseValue>& list) {
  out << '[';
  for (std::size_t i = 0; i < list.size(); ++i) {
    if (i) out << ',';
    out << "{\"owner\":\"" << list[i].owner.text() << "\",\"property\":";
    text(out, list[i].property);
    out << ",\"value\":";
    value(out, list[i].value);
    out << '}';
  }
  out << ']';
}
const Json* typed(const Json& object, std::string_view key, Json::Kind kind) {
  const auto* member = object.kind == Json::Kind::object ? object.member(key) : nullptr;
  return member && member->kind == kind ? member : nullptr;
}
// A value of the property's type on its owner.
std::optional<AnimationValue> read_value(const Document& document, const Uuid& owner, std::string_view property,
                                         const Json* json) {
  const auto type = json ? animatable_property_type(document, owner, property) : std::nullopt;
  if (!type) return std::nullopt;
  switch (*type) {
    case AnimationValueType::number:
      if (json->kind == Json::Kind::number && std::isfinite(json->number)) return json->number;
      return std::nullopt;
    case AnimationValueType::integer:
      if (json->kind == Json::Kind::number && std::isfinite(json->number) &&
          json->number == std::floor(json->number) &&
          json->number >= -0x1p63 && json->number < 0x1p63)
        return static_cast<std::int64_t>(json->number);
      return std::nullopt;
    case AnimationValueType::boolean:
      if (json->kind == Json::Kind::boolean) return json->boolean;
      return std::nullopt;
    case AnimationValueType::color:
      if (json->kind != Json::Kind::string) return std::nullopt;
      if (const auto color = detail::decoded_document_color(json->string)) return *color;
      return std::nullopt;
    default:
      if (json->kind == Json::Kind::string) return json->string;
      return std::nullopt;
  }
}
bool read_values(const Document& document, const Json* json, std::vector<RigPoseValue>& out) {
  if (!json || json->kind != Json::Kind::array) return false;
  for (const auto& item : json->array) {
    const auto* owner = typed(item, "owner", Json::Kind::string);
    const auto* property = typed(item, "property", Json::Kind::string);
    if (!owner || !property || !is_uuid_v7(owner->string)) return false;
    const Uuid id{owner->string};
    // A value whose object or property no longer exists is dropped, never fatal.
    if (auto stored = document.contains_node(id) ? read_value(document, id, property->string, item.member("value"))
                                                 : std::nullopt)
      out.push_back({id, property->string, std::move(*stored)});
  }
  return true;
}

std::string encode_rig_poses(const Document& document) {
  std::ostringstream out;
  out << std::setprecision(17) << '[';
  bool first = true;
  for (const auto& stack : document.object_constraints.all())
    for (const auto& tag : stack.tags) {
      if (tag.kind != ObjectConstraintKind::poses) continue;
      if (!first) out << ',';
      first = false;
      out << "{\"tag\":\"" << tag.id.text() << "\",\"neutral\":";
      values(out, tag.poses.neutral);
      out << ",\"poses\":[";
      for (std::size_t i = 0; i < tag.poses.poses.size(); ++i) {
        const auto& pose = tag.poses.poses[i];
        if (i) out << ',';
        out << "{\"id\":\"" << pose.id.text() << "\",\"name\":";
        text(out, pose.name);
        out << ",\"weight\":" << pose.weight << ",\"values\":";
        values(out, pose.values);
        out << '}';
      }
      out << "]}";
    }
  out << ']';
  return first ? std::string{} : out.str();
}

bool decode_rig_poses(Document& document, const Json& json, std::string& error) {
  error = "invalid rig poses";
  if (json.kind != Json::Kind::array) return false;
  for (const auto& encoded : json.array) {
    const auto* id = typed(encoded, "tag", Json::Kind::string);
    const auto* list = typed(encoded, "poses", Json::Kind::array);
    const auto tag = id && is_uuid_v7(id->string) ? std::optional{Uuid{id->string}} : std::nullopt;
    const auto owner = tag ? document.object_constraints.owner_of_tag(*tag) : std::nullopt;
    if (!owner || !list || document.object_constraints.tag(*tag)->kind != ObjectConstraintKind::poses) return false;
    RigPoseSet set;
    if (!read_values(document, encoded.member("neutral"), set.neutral)) return false;
    std::unordered_set<std::string> neutral, ids;
    for (const auto& value : set.neutral) neutral.insert(value.owner.text() + '\n' + value.property);
    for (const auto& item : list->array) {
      const auto* pose_id = typed(item, "id", Json::Kind::string);
      const auto* name = typed(item, "name", Json::Kind::string);
      const auto* weight = typed(item, "weight", Json::Kind::number);
      if (!pose_id || !name || !weight || !is_uuid_v7(pose_id->string) || !ids.insert(pose_id->string).second) return false;
      RigPose pose{Uuid{pose_id->string}, name->string, weight->number, {}};
      if (!read_values(document, item.member("values"), pose.values)) return false;
      std::erase_if(pose.values, [&](const RigPoseValue& value) { return !neutral.contains(value.owner.text() + '\n' + value.property); });
      set.poses.push_back(std::move(pose));
    }
    if (!valid_rig_pose_set(document, *owner, set)) return false;
    document.object_constraints.mutable_tag(*tag)->poses = std::move(set);
  }
  error.clear();
  return true;
}

std::string encode_rig_symmetry(const Document& document) {
  std::ostringstream out;
  out << std::setprecision(17) << '[';
  for (std::size_t i = 0; i < document.rig_symmetry.all().size(); ++i) {
    const auto& pair = document.rig_symmetry.all()[i];
    if (i) out << ',';
    out << "{\"first\":\"" << pair.first.text() << "\",\"second\":\"" << pair.second.text() << "\",\"kind\":\""
        << (pair.kind == RigSymmetryKind::carried ? "carried" : "mirror") << "\",\"centre\":[" << pair.reflection.centre.x
        << ',' << pair.reflection.centre.y << "],\"angle\":" << pair.reflection.angle << '}';
  }
  out << ']';
  return out.str();
}

bool decode_rig_symmetry(Document& document, const Json& json, std::string& error) {
  error = "invalid rig symmetry";
  if (json.kind != Json::Kind::array) return false;
  for (const auto& encoded : json.array) {
    const auto* first = typed(encoded, "first", Json::Kind::string);
    const auto* second = typed(encoded, "second", Json::Kind::string);
    const auto* kind = typed(encoded, "kind", Json::Kind::string);
    const auto* centre = typed(encoded, "centre", Json::Kind::array);
    const auto* angle = typed(encoded, "angle", Json::Kind::number);
    if (!first || !second || !kind || !centre || !angle || centre->array.size() != 2 ||
        std::ranges::any_of(centre->array, [](const Json& c) { return c.kind != Json::Kind::number; }) ||
        !is_uuid_v7(first->string) || !is_uuid_v7(second->string) || (kind->string != "mirror" && kind->string != "carried"))
      return false;
    const Uuid a{first->string}, b{second->string};
    // Each node is in one pair.
    if (document.rig_symmetry.pair_of(a) || document.rig_symmetry.pair_of(b) ||
        !document.rig_symmetry.pair({a, b, kind->string == "carried" ? RigSymmetryKind::carried : RigSymmetryKind::mirror,
                                     {{centre->array[0].number, centre->array[1].number}, angle->number}}))
      return false;
  }
  error.clear();
  return true;
}
}  // namespace

std::string encode_rig_records(const Document& document) {
  std::string out;
  if (const auto poses = encode_rig_poses(document); !poses.empty()) out += ",\n  \"rig_poses\":" + poses;
  if (!document.rig_symmetry.all().empty()) out += ",\n  \"rig_symmetry\":" + encode_rig_symmetry(document);
  if (!document.characters.all().empty()) out += ",\n  \"characters\":" + encode_character_definitions(document);
  if (!document.character_templates.all().empty())
    out += ",\n  \"character_templates\":" + encode_character_templates(document);
  return out;
}

bool decode_rig_records(Document& document, const Json& root, std::string& error) {
  if (const auto* poses = root.member("rig_poses"); poses && !decode_rig_poses(document, *poses, error)) return false;
  if (const auto* pairs = root.member("rig_symmetry"); pairs && !decode_rig_symmetry(document, *pairs, error)) return false;
  if (const auto* characters = root.member("characters");
      characters && !decode_character_definitions(document, *characters, error))
    return false;
  if (const auto* templates = root.member("character_templates");
      templates && !decode_character_templates(document, *templates, error))
    return false;
  return true;
}

}  // namespace vecto::core
