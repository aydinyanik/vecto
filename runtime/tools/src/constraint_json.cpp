// GAME-020: the JSON form of the constraint program, member "constraints"
// (runtime/spec/format.md, section "Constraints"). json_read.cpp and json_write.cpp call
// these for the member; everything about its content lives here.

#include "constraint_json.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime/constraint_stateful.hpp"  // GAME-021
#include "vecto_runtime/controls_format.hpp"  // GAME-022

#include <array>
#include <charconv>
#include <initializer_list>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace vecto_runtime::tools {

namespace {

using json::Type;
using json::Value;

// --- Reading ------------------------------------------------------------------------

class Reader final {
 public:
  Reader(const ConstraintIdMap& nodes, CharacterData& out, std::string& error) : nodes_(nodes), out_(out), error_(error) {}

  bool fail(const Value& at, const std::string& message) {
    if (error_.empty()) {
      error_ = "line " + std::to_string(at.line) + ", column " + std::to_string(at.column) + ": " + message;
    }
    return false;
  }

  // The members of an object, each required, in any order, nothing else.
  bool members(const Value& object, const std::string& where, std::initializer_list<std::string_view> names,
               std::vector<const Value*>& found) {
    if (object.type != Type::object) {
      return fail(object, where + " must be an object");
    }
    found.assign(names.size(), nullptr);
    for (const auto& [name, value] : object.members) {
      std::size_t index = 0;
      for (const auto known : names) {
        if (known == name) {
          break;
        }
        ++index;
      }
      if (index == names.size()) {
        return fail(value, where + " has the unknown member '" + name + "'");
      }
      if (found[index] != nullptr) {
        return fail(value, where + " repeats the member '" + name + "'");
      }
      found[index] = &value;
    }
    std::size_t index = 0;
    for (const auto known : names) {
      if (found[index++] == nullptr) {
        return fail(object, where + " needs the member '" + std::string(known) + "'");
      }
    }
    return true;
  }

  bool number(const Value& value, const std::string& where, float& out) {
    if (value.type != Type::number) {
      return fail(value, where + " must be a number");
    }
    const char* begin = value.text.data();
    const char* end = begin + value.text.size();
    const auto result = parse_decimal(begin, end, out);
    if (result.ec != std::errc() || result.ptr != end) {
      return fail(value, where + " is out of the 32-bit float range");
    }
    return true;
  }

  bool boolean(const Value& value, const std::string& where, bool& out) {
    if (value.type != Type::boolean) {
      return fail(value, where + " must be true or false");
    }
    out = value.boolean;
    return true;
  }

  bool text(const Value& value, const std::string& where, std::uint32_t& out) {
    if (value.type != Type::string) {
      return fail(value, where + " must be a string");
    }
    out = out_.intern(value.text);
    return true;
  }

  bool node(const Value& value, const std::string& where, bool nullable, std::uint32_t& out) {
    if (value.type == Type::null && nullable) {
      out = kNone;
      return true;
    }
    if (value.type != Type::string) {
      return fail(value, where + " must be a node id" + (nullable ? " or null" : ""));
    }
    const auto found = nodes_.find(value.text);
    if (found == nodes_.end()) {
      return fail(value, where + " names no node");
    }
    out = found->second;
    return true;
  }

  bool name_of(const Value& value, const std::string& where, std::string_view (*name)(std::uint32_t),
               std::uint32_t limit, std::uint32_t& out) {
    if (value.type == Type::string) {
      for (std::uint32_t index = 0; index < limit; ++index) {
        if (name(index) == value.text) {
          out = index;
          return true;
        }
      }
    }
    return fail(value, where + " is not a known name");
  }

  bool numbers(const Value& value, const std::string& where, float* out, std::size_t count) {
    if (value.type != Type::array || value.items.size() != count) {
      return fail(value, where + " must be an array of " + std::to_string(count) + " numbers");
    }
    for (std::size_t index = 0; index < count; ++index) {
      if (!number(value.items[index], where + "[" + std::to_string(index) + "]", out[index])) {
        return false;
      }
    }
    return true;
  }

  bool run(const Value& value) {
    std::vector<const Value*> top;
    if (!members(value, "constraints", {"bone_rests", "program"}, top)) {
      return false;
    }
    return bone_rests(*top[0]) && program(*top[1]);
  }

 private:
  bool bone_rests(const Value& list) {
    if (list.type != Type::array) {
      return fail(list, "constraints.bone_rests must be an array");
    }
    out_.bone_rests.assign(out_.nodes.size(), 0.0f);
    for (std::size_t index = 0; index < list.items.size(); ++index) {
      const std::string where = "constraints.bone_rests[" + std::to_string(index) + "]";
      std::vector<const Value*> fields;
      std::uint32_t at = kNone;
      float rest = 0;
      if (!members(list.items[index], where, {"node", "rest"}, fields) || !node(*fields[0], where + ".node", false, at) ||
          !number(*fields[1], where + ".rest", rest)) {
        return false;
      }
      out_.bone_rests[at] = rest;
    }
    return true;
  }

  bool program(const Value& list) {
    if (list.type != Type::array) {
      return fail(list, "constraints.program must be an array");
    }
    for (std::size_t index = 0; index < list.items.size(); ++index) {
      if (!entry(list.items[index], "constraints.program[" + std::to_string(index) + "]")) {
        return false;
      }
    }
    return true;
  }

  bool entry(const Value& value, const std::string& where) {
    std::vector<const Value*> f;
    if (!members(value, where,
                 {"id", "name", "kind", "owner", "strength", "space", "channels", "stretch", "flip_bend",
                  "distance_mode", "axis", "end_bone", "end_target", "bend_target", "params", "targets"},
                 f)) {
      return false;
    }
    ConstraintRecord record{};
    bool channels[5] = {};
    bool stretch = false;
    bool flip = false;
    const auto kind_name = [](std::uint32_t value) { return constraint_kind_name(static_cast<ConstraintKind>(value)); };
    const auto space_name = [](std::uint32_t value) -> std::string_view { return value == 0 ? "world" : "local"; };
    const auto mode_name = [](std::uint32_t value) -> std::string_view { return value == 0 ? "keep" : "limit"; };
    std::uint32_t space = 0;
    std::uint32_t mode = 0;
    if (!text(*f[0], where + ".id", record.id) || !text(*f[1], where + ".name", record.name) ||
        !name_of(*f[2], where + ".kind", kind_name, kConstraintKindNameLimit /* GAME-021 */, record.kind) ||
        !node(*f[3], where + ".owner", false, record.owner) || !number(*f[4], where + ".strength", record.strength) ||
        !name_of(*f[5], where + ".space", space_name, 2, space)) {
      return false;
    }
    if (f[6]->type != Type::array || f[6]->items.size() != 5) {
      return fail(*f[6], where + ".channels must be an array of 5 booleans");
    }
    for (std::size_t index = 0; index < 5; ++index) {
      if (!boolean(f[6]->items[index], where + ".channels", channels[index])) {
        return false;
      }
    }
    if (!boolean(*f[7], where + ".stretch", stretch) || !boolean(*f[8], where + ".flip_bend", flip) ||
        !name_of(*f[9], where + ".distance_mode", mode_name, 2, mode) ||
        !name_of(*f[10], where + ".axis", constraint_axis_name, 4, record.axis) ||
        !node(*f[11], where + ".end_bone", true, record.end_bone) ||
        !node(*f[12], where + ".end_target", true, record.end_target) ||
        !node(*f[13], where + ".bend_target", true, record.bend_target) ||
        !numbers(*f[14], where + ".params", record.params, kConstraintParamCount)) {
      return false;
    }
    static constexpr std::uint32_t kChannelFlags[5] = {kConstraintPositionX, kConstraintPositionY, kConstraintRotation,
                                                       kConstraintScaleX, kConstraintScaleY};
    record.flags = (space != 0 ? kConstraintLocal : 0) | (stretch ? kConstraintStretch : 0) |
                   (flip ? kConstraintFlipBend : 0) | (mode != 0 ? kConstraintDistanceLimit : 0);
    for (std::size_t index = 0; index < 5; ++index) {
      record.flags |= channels[index] ? kChannelFlags[index] : 0;
    }
    if (f[15]->type != Type::array) {
      return fail(*f[15], where + ".targets must be an array");
    }
    record.first_target = static_cast<std::uint32_t>(out_.constraint_targets.size());
    record.target_count = static_cast<std::uint32_t>(f[15]->items.size());
    for (std::size_t index = 0; index < f[15]->items.size(); ++index) {
      const std::string at = where + ".targets[" + std::to_string(index) + "]";
      std::vector<const Value*> t;
      ConstraintTargetRecord target{};
      float offset[5] = {};
      if (!members(f[15]->items[index], at, {"node", "weight", "offset"}, t) ||
          !node(*t[0], at + ".node", false, target.node) || !number(*t[1], at + ".weight", target.weight) ||
          !numbers(*t[2], at + ".offset", offset, 5)) {
        return false;
      }
      target.offset_x = offset[0];
      target.offset_y = offset[1];
      target.offset_rotation = offset[2];
      target.offset_scale_x = offset[3];
      target.offset_scale_y = offset[4];
      out_.constraint_targets.push_back(target);
    }
    out_.constraints.push_back(record);
    return true;
  }

  const ConstraintIdMap& nodes_;
  CharacterData& out_;
  std::string& error_;
};

// --- Writing ------------------------------------------------------------------------

std::string number(float value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

std::string quoted(std::string_view text) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out = "\"";
  for (const char character : text) {
    const auto byte = static_cast<unsigned char>(character);
    if (character == '"' || character == '\\') {
      out += '\\';
      out += character;
    } else if (character == '\n') {
      out += "\\n";
    } else if (character == '\r') {
      out += "\\r";
    } else if (character == '\t') {
      out += "\\t";
    } else if (byte < 0x20) {
      out += "\\u00";
      out += kHex[byte >> 4];
      out += kHex[byte & 0x0F];
    } else {
      out += character;
    }
  }
  return out + "\"";
}

std::string padding(int depth) {
  return std::string(static_cast<std::size_t>(depth) * 2, ' ');
}

using Members = std::vector<std::pair<std::string_view, std::string>>;

std::string object(const Members& members, int depth) {
  std::string out = "{\n";
  for (std::size_t index = 0; index < members.size(); ++index) {
    out += padding(depth + 1) + quoted(members[index].first) + ": " + members[index].second;
    out += index + 1 < members.size() ? ",\n" : "\n";
  }
  return out + padding(depth) + "}";
}

std::string inline_object(const Members& members) {
  std::string out = "{";
  for (std::size_t index = 0; index < members.size(); ++index) {
    out += quoted(members[index].first) + ": " + members[index].second;
    out += index + 1 < members.size() ? ", " : "";
  }
  return out + "}";
}

std::string array(const std::vector<std::string>& items, int depth) {
  if (items.empty()) {
    return "[]";
  }
  std::string out = "[\n";
  for (std::size_t index = 0; index < items.size(); ++index) {
    out += padding(depth + 1) + items[index];
    out += index + 1 < items.size() ? ",\n" : "\n";
  }
  return out + padding(depth) + "]";
}

std::string inline_array(const std::vector<std::string>& items) {
  std::string out = "[";
  for (std::size_t index = 0; index < items.size(); ++index) {
    out += items[index];
    out += index + 1 < items.size() ? ", " : "";
  }
  return out + "]";
}

std::string boolean(bool value) {
  return value ? "true" : "false";
}

}  // namespace

bool collect_constraint_ids(const json::Value& constraints, ConstraintIdMap& ids, std::string& error) {
  if (constraints.type != Type::object) {
    return true;  // read_constraint_json reports it
  }
  for (const auto& [name, value] : constraints.members) {
    if (name != "program" || value.type != Type::array) {
      continue;
    }
    for (std::size_t index = 0; index < value.items.size(); ++index) {
      for (const auto& [member, id] : value.items[index].members) {
        if (member != "id") {
          continue;
        }
        if (id.type != Type::string || !ids.emplace(id.text, static_cast<std::uint32_t>(index)).second) {
          error = "line " + std::to_string(id.line) + ", column " + std::to_string(id.column) +
                  ": constraint ids must be unique strings";
          return false;
        }
      }
    }
  }
  return true;
}

bool read_constraint_json(const json::Value& constraints, const ConstraintIdMap& node_ids, CharacterData& out,
                          std::string& error) {
  return Reader(node_ids, out, error).run(constraints);
}

std::string write_constraint_json(const CharacterData& data) {
  const auto id_of = [&](std::uint32_t node) {
    return node < data.nodes.size() ? quoted(data.text(data.nodes[node].id)) : std::string("null");
  };
  std::vector<std::string> rests;
  for (std::uint32_t node = 0; node < data.nodes.size() && node < data.bone_rests.size(); ++node) {
    if (data.nodes[node].kind == static_cast<std::uint32_t>(NodeKind::bone)) {
      rests.push_back(inline_object({{"node", id_of(node)}, {"rest", number(data.bone_rests[node])}}));
    }
  }
  std::vector<std::string> entries;
  for (const ConstraintRecord& record : data.constraints) {
    std::vector<std::string> channels;
    for (const std::uint32_t flag :
         {kConstraintPositionX, kConstraintPositionY, kConstraintRotation, kConstraintScaleX, kConstraintScaleY}) {
      channels.push_back(boolean((record.flags & flag) != 0));
    }
    std::vector<std::string> params;
    for (const float value : record.params) {
      params.push_back(number(value));
    }
    std::vector<std::string> targets;
    for (std::uint32_t index = 0; index < record.target_count; ++index) {
      const ConstraintTargetRecord& target = data.constraint_targets.at(record.first_target + index);
      targets.push_back(inline_object({{"node", id_of(target.node)},
                                       {"weight", number(target.weight)},
                                       {"offset", inline_array({number(target.offset_x), number(target.offset_y),
                                                                number(target.offset_rotation),
                                                                number(target.offset_scale_x),
                                                                number(target.offset_scale_y)})}}));
    }
    const Members members{
        {"id", quoted(data.text(record.id))},
        {"name", quoted(data.text(record.name))},
        {"kind", quoted(constraint_kind_name(static_cast<ConstraintKind>(record.kind)))},
        {"owner", id_of(record.owner)},
        {"strength", number(record.strength)},
        {"space", quoted((record.flags & kConstraintLocal) != 0 ? "local" : "world")},
        {"channels", inline_array(channels)},
        {"stretch", boolean((record.flags & kConstraintStretch) != 0)},
        {"flip_bend", boolean((record.flags & kConstraintFlipBend) != 0)},
        {"distance_mode", quoted((record.flags & kConstraintDistanceLimit) != 0 ? "limit" : "keep")},
        {"axis", quoted(constraint_axis_name(record.axis))},
        {"end_bone", id_of(record.end_bone)},
        {"end_target", id_of(record.end_target)},
        {"bend_target", id_of(record.bend_target)},
        {"params", inline_array(params)},
        {"targets", array(targets, 4)},
    };
    entries.push_back(object(members, 3));
  }
  return object({{"bone_rests", array(rests, 2)}, {"program", array(entries, 2)}}, 1);
}

}  // namespace vecto_runtime::tools
