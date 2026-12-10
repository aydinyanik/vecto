// GAME-022: the JSON form of chunk CTRL (runtime/spec/format.md, section "Controls, poses and
// paths"). json_read.cpp and json_write.cpp call these; everything about the member's content
// and the points of path attachments lives here.

#include "control_json.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include "vecto_runtime/controls_format.hpp"

#include <charconv>
#include <initializer_list>
#include <string_view>
#include <system_error>

namespace vecto_runtime::tools::control_json {

namespace {

using json::Type;
using json::Value;

// --- Reading ------------------------------------------------------------------------

class Reader final {
 public:
  Reader(CharacterData& out, Problem& problem) : out_(out), problem_(problem) {}

  bool fail(const Value& at, const std::string& message) {
    if (problem_.message.empty()) {
      problem_.at = &at;
      problem_.message = message;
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

  bool index(const Value& value, const std::string& where, std::uint32_t& out) {
    if (value.type != Type::number) {
      return fail(value, where + " must be an index");
    }
    const char* begin = value.text.data();
    const char* end = begin + value.text.size();
    const auto result = std::from_chars(begin, end, out);
    if (result.ec != std::errc() || result.ptr != end) {
      return fail(value, where + " must be an index");
    }
    return true;
  }

  bool pair(const Value& value, const std::string& where, float& first, float& second) {
    if (value.type != Type::array || value.items.size() != 2) {
      return fail(value, where + " must be an array of 2 numbers");
    }
    return number(value.items[0], where + "[0]", first) && number(value.items[1], where + "[1]", second);
  }

  bool text(const Value& value, const std::string& where, std::uint32_t& out) {
    if (value.type != Type::string) {
      return fail(value, where + " must be a string");
    }
    out = out_.intern(value.text);
    return true;
  }

  bool reference(const Value& value, const std::string& where, const IdMap& ids, bool nullable, std::uint32_t& out) {
    if (value.type == Type::null && nullable) {
      out = kNone;
      return true;
    }
    if (value.type != Type::string) {
      return fail(value, where + " must be an id" + (nullable ? " or null" : ""));
    }
    const auto found = ids.find(value.text);
    if (found == ids.end()) {
      return fail(value, where + " names no element of its kind");
    }
    out = found->second;
    return true;
  }

  bool choice(const Value& value, const std::string& where, std::initializer_list<std::string_view> names,
              std::uint32_t& out) {
    if (value.type == Type::string) {
      std::uint32_t at = 0;
      for (const auto name : names) {
        if (name == value.text) {
          out = at;
          return true;
        }
        ++at;
      }
    }
    return fail(value, where + " is not a known name");
  }

  bool array(const Value& value, const std::string& where) {
    return value.type == Type::array || fail(value, where + " must be an array");
  }

  bool run(const Value& value, const References& refs) {
    std::vector<const Value*> top;
    if (!members(value, "controls", {"controls", "pose_sets", "path_follows"}, top)) {
      return false;
    }
    return controls(*top[0], refs) && pose_sets(*top[1], refs) && path_follows(*top[2], refs);
  }

  bool points(const Value& list, const std::string& where, PathRecord path) {
    if (!array(list, where + ".points")) {
      return false;
    }
    path.first_point = static_cast<std::uint32_t>(out_.path_points.size());
    path.point_count = static_cast<std::uint32_t>(list.items.size());
    for (std::size_t at = 0; at < list.items.size(); ++at) {
      const Value& item = list.items[at];
      const std::string place = where + ".points[" + std::to_string(at) + "]";
      if (item.type != Type::array || item.items.size() != 5) {
        return fail(item, place + " must be [x, y, length, tangent_x, tangent_y]");
      }
      PathPointRecord point{};
      if (!number(item.items[0], place, point.x) || !number(item.items[1], place, point.y) ||
          !number(item.items[2], place, point.length) || !number(item.items[3], place, point.tangent_x) ||
          !number(item.items[4], place, point.tangent_y)) {
        return false;
      }
      out_.path_points.push_back(point);
    }
    out_.paths.push_back(path);
    return true;
  }

 private:
  bool controls(const Value& list, const References& refs) {
    if (!array(list, "controls.controls")) {
      return false;
    }
    for (std::size_t at = 0; at < list.items.size(); ++at) {
      const std::string where = "controls.controls[" + std::to_string(at) + "]";
      std::vector<const Value*> f;
      ControlRecord control{};
      if (!members(list.items[at], where, {"id", "name", "node", "kind", "value", "range_x", "range_y", "neutral", "step"},
                   f) ||
          !text(*f[0], where + ".id", control.id) || !text(*f[1], where + ".name", control.name) ||
          !reference(*f[2], where + ".node", refs.nodes, true, control.node) ||
          !choice(*f[3], where + ".kind", {"slider", "region"}, control.kind) ||
          !pair(*f[4], where + ".value", control.value_x, control.value_y) ||
          !pair(*f[5], where + ".range_x", control.minimum_x, control.maximum_x) ||
          !pair(*f[6], where + ".range_y", control.minimum_y, control.maximum_y) ||
          !pair(*f[7], where + ".neutral", control.neutral_x, control.neutral_y) ||
          !number(*f[8], where + ".step", control.step)) {
        return false;
      }
      out_.controls.push_back(control);
    }
    return true;
  }

  bool target(const Value& value, const std::string& where, const References& refs) {
    if (value.type != Type::object) {
      return fail(value, where + " must be an object");
    }
    bool slot = false;
    for (const auto& member : value.members) {
      slot = slot || member.first == "slot";
    }
    std::vector<const Value*> f;
    PoseTargetRecord record{};
    if (!members(value, where, {slot ? "slot" : "node", "channel", "blend", "neutral"}, f) ||
        !reference(*f[0], where + (slot ? ".slot" : ".node"), slot ? refs.slots : refs.nodes, false, record.target)) {
      return false;
    }
    record.target_kind = static_cast<std::uint32_t>(slot ? TargetKind::slot : TargetKind::node);
    if (slot) {
      if (f[1]->type != Type::string || f[1]->text != "visible") {
        return fail(*f[1], where + ".channel of a slot target must be \"visible\"");
      }
      record.channel = static_cast<std::uint32_t>(Channel::visible);
    } else if (!choice(*f[1], where + ".channel", {"translate_x", "translate_y", "rotate", "scale_x", "scale_y", "stretch"},
                       record.channel)) {
      return false;
    }
    if (!choice(*f[2], where + ".blend", {"add", "multiply", "step"}, record.blend) ||
        !number(*f[3], where + ".neutral", record.neutral)) {
      return false;
    }
    out_.pose_targets.push_back(record);
    return true;
  }

  bool drive(const Value& value, const std::string& where, const References& refs, PoseRecord& pose) {
    if (value.type == Type::null) {
      pose.control = kNone;
      return true;
    }
    std::vector<const Value*> f;
    return members(value, where, {"control", "axis", "mode", "input", "curve", "output"}, f) &&
           reference(*f[0], where + ".control", refs.controls, false, pose.control) &&
           choice(*f[1], where + ".axis", {"x", "y"}, pose.axis) &&
           choice(*f[2], where + ".mode", {"replace", "add", "multiply"}, pose.mode) &&
           pair(*f[3], where + ".input", pose.input_min, pose.input_max) &&
           pair(*f[4], where + ".curve", pose.curve_start, pose.curve_end) &&
           pair(*f[5], where + ".output", pose.output_min, pose.output_max);
  }

  bool pose(const Value& value, const std::string& where, const References& refs, std::uint32_t first_target) {
    std::vector<const Value*> f;
    PoseRecord pose{};
    if (!members(value, where, {"id", "name", "weight", "drive", "values"}, f) ||
        !text(*f[0], where + ".id", pose.id) || !text(*f[1], where + ".name", pose.name) ||
        !number(*f[2], where + ".weight", pose.weight) || !drive(*f[3], where + ".drive", refs, pose) ||
        !array(*f[4], where + ".values")) {
      return false;
    }
    pose.first_value = static_cast<std::uint32_t>(out_.pose_values.size());
    pose.value_count = static_cast<std::uint32_t>(f[4]->items.size());
    for (std::size_t at = 0; at < f[4]->items.size(); ++at) {
      const Value& item = f[4]->items[at];
      const std::string place = where + ".values[" + std::to_string(at) + "]";
      if (item.type != Type::array || item.items.size() != 2) {
        return fail(item, place + " must be [target, value]");
      }
      PoseValueRecord record{};
      if (!index(item.items[0], place + "[0]", record.target) || !number(item.items[1], place + "[1]", record.value)) {
        return false;
      }
      record.target += first_target;
      out_.pose_values.push_back(record);
    }
    out_.poses.push_back(pose);
    return true;
  }

  bool pose_sets(const Value& list, const References& refs) {
    if (!array(list, "controls.pose_sets")) {
      return false;
    }
    for (std::size_t at = 0; at < list.items.size(); ++at) {
      const std::string where = "controls.pose_sets[" + std::to_string(at) + "]";
      std::vector<const Value*> f;
      PoseSetRecord set{};
      if (!members(list.items[at], where, {"id", "name", "strength", "targets", "poses"}, f) ||
          !text(*f[0], where + ".id", set.id) || !text(*f[1], where + ".name", set.name) ||
          !number(*f[2], where + ".strength", set.strength) || !array(*f[3], where + ".targets") ||
          !array(*f[4], where + ".poses")) {
        return false;
      }
      set.first_target = static_cast<std::uint32_t>(out_.pose_targets.size());
      set.target_count = static_cast<std::uint32_t>(f[3]->items.size());
      for (std::size_t t = 0; t < f[3]->items.size(); ++t) {
        if (!target(f[3]->items[t], where + ".targets[" + std::to_string(t) + "]", refs)) {
          return false;
        }
      }
      set.first_pose = static_cast<std::uint32_t>(out_.poses.size());
      set.pose_count = static_cast<std::uint32_t>(f[4]->items.size());
      for (std::size_t p = 0; p < f[4]->items.size(); ++p) {
        if (!pose(f[4]->items[p], where + ".poses[" + std::to_string(p) + "]", refs, set.first_target)) {
          return false;
        }
      }
      out_.pose_sets.push_back(set);
    }
    return true;
  }

  bool path_follows(const Value& list, const References& refs) {
    if (!array(list, "controls.path_follows")) {
      return false;
    }
    for (std::size_t at = 0; at < list.items.size(); ++at) {
      const std::string where = "controls.path_follows[" + std::to_string(at) + "]";
      std::vector<const Value*> f;
      std::uint32_t constraint = kNone;
      std::uint32_t target = 0;
      PathFollowRecord record{};
      if (!members(list.items[at], where, {"constraint", "target", "path"}, f) ||
          !reference(*f[0], where + ".constraint", refs.constraints, false, constraint) ||
          !index(*f[1], where + ".target", target) ||
          !reference(*f[2], where + ".path", refs.attachments, false, record.attachment)) {
        return false;
      }
      const ConstraintRecord& entry = out_.constraints.at(constraint);
      if (target >= entry.target_count) {
        return fail(*f[1], where + ".target is not a target of its constraint");
      }
      record.constraint_target = entry.first_target + target;
      out_.path_follows.push_back(record);
    }
    return true;
  }

  CharacterData& out_;
  Problem& problem_;
};

// --- Writing ------------------------------------------------------------------------

std::string number(float value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

std::string integer(std::uint32_t value) {
  char buffer[16];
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

std::string pair(float first, float second) {
  return "[" + number(first) + ", " + number(second) + "]";
}

template <class Record>
std::string id_of(const CharacterData& data, const std::vector<Record>& records, std::uint32_t index) {
  return index < records.size() ? quoted(data.text(records[index].id)) : std::string("null");
}

constexpr std::string_view kBlendNames[] = {"add", "multiply", "step"};
constexpr std::string_view kModeNames[] = {"replace", "add", "multiply"};

std::string pose_target_json(const CharacterData& data, const PoseTargetRecord& target) {
  const bool slot = target.target_kind == static_cast<std::uint32_t>(TargetKind::slot);
  return inline_object({
      {slot ? "slot" : "node", slot ? id_of(data, data.slots, target.target) : id_of(data, data.nodes, target.target)},
      {"channel", quoted(channel_name(static_cast<Channel>(target.channel)))},
      {"blend", quoted(target.blend < 3 ? kBlendNames[target.blend] : "")},
      {"neutral", number(target.neutral)},
  });
}

std::string pose_json(const CharacterData& data, const PoseRecord& pose, std::uint32_t first_target) {
  std::string drive = "null";
  if (pose.control != kNone) {
    drive = inline_object({
        {"control", id_of(data, data.controls, pose.control)},
        {"axis", quoted(pose.axis != 0 ? "y" : "x")},
        {"mode", quoted(pose.mode < 3 ? kModeNames[pose.mode] : "")},
        {"input", pair(pose.input_min, pose.input_max)},
        {"curve", pair(pose.curve_start, pose.curve_end)},
        {"output", pair(pose.output_min, pose.output_max)},
    });
  }
  std::vector<std::string> values;
  for (std::uint32_t index = 0; index < pose.value_count; ++index) {
    const PoseValueRecord& value = data.pose_values.at(pose.first_value + index);
    values.push_back("[" + integer(value.target - first_target) + ", " + number(value.value) + "]");
  }
  return object({{"id", quoted(data.text(pose.id))},
                 {"name", quoted(data.text(pose.name))},
                 {"weight", number(pose.weight)},
                 {"drive", drive},
                 {"values", array(values, 5)}},
                4);
}

}  // namespace

bool collect_ids(const json::Value& controls, IdMap& control_ids, IdMap& pose_ids, Problem& problem) {
  if (controls.type != Type::object) {
    return true;  // read() reports it
  }
  const auto collect = [&](const Value& item, IdMap& ids, std::uint32_t index) {
    for (const auto& [member, id] : item.members) {
      if (member != "id") {
        continue;
      }
      if (id.type != Type::string || !ids.emplace(id.text, index).second) {
        problem.at = &id;
        problem.message = "control and pose ids must be unique strings";
        return false;
      }
    }
    return true;
  };
  std::uint32_t pose_index = 0;
  for (const auto& [name, value] : controls.members) {
    if (value.type != Type::array) {
      continue;
    }
    if (name == "controls") {
      for (std::size_t index = 0; index < value.items.size(); ++index) {
        if (!collect(value.items[index], control_ids, static_cast<std::uint32_t>(index))) {
          return false;
        }
      }
    }
    if (name != "pose_sets") {
      continue;
    }
    for (const Value& set : value.items) {
      for (const auto& [member, poses] : set.members) {
        if (member != "poses" || poses.type != Type::array) {
          continue;
        }
        for (const Value& pose : poses.items) {
          if (!collect(pose, pose_ids, pose_index++)) {
            return false;
          }
        }
      }
    }
  }
  return true;
}

bool read(const json::Value& controls, const References& references, CharacterData& out, Problem& problem) {
  return Reader(out, problem).run(controls, references);
}

bool read_path_points(const json::Value& points, const std::string& where, PathRecord path, CharacterData& out,
                      Problem& problem) {
  return Reader(out, problem).points(points, where, path);
}

std::string write(const CharacterData& data) {
  if (data.controls.empty() && data.pose_sets.empty() && data.paths.empty()) {
    return {};
  }
  std::vector<std::string> controls;
  for (const ControlRecord& control : data.controls) {
    controls.push_back(object({{"id", quoted(data.text(control.id))},
                               {"name", quoted(data.text(control.name))},
                               {"node", id_of(data, data.nodes, control.node)},
                               {"kind", quoted(control.kind != 0 ? "region" : "slider")},
                               {"value", pair(control.value_x, control.value_y)},
                               {"range_x", pair(control.minimum_x, control.maximum_x)},
                               {"range_y", pair(control.minimum_y, control.maximum_y)},
                               {"neutral", pair(control.neutral_x, control.neutral_y)},
                               {"step", number(control.step)}},
                              2));
  }
  std::vector<std::string> sets;
  for (const PoseSetRecord& set : data.pose_sets) {
    std::vector<std::string> targets;
    for (std::uint32_t index = 0; index < set.target_count; ++index) {
      targets.push_back(pose_target_json(data, data.pose_targets.at(set.first_target + index)));
    }
    std::vector<std::string> poses;
    for (std::uint32_t index = 0; index < set.pose_count; ++index) {
      poses.push_back(pose_json(data, data.poses.at(set.first_pose + index), set.first_target));
    }
    sets.push_back(object({{"id", quoted(data.text(set.id))},
                           {"name", quoted(data.text(set.name))},
                           {"strength", number(set.strength)},
                           {"targets", array(targets, 3)},
                           {"poses", array(poses, 3)}},
                          2));
  }
  std::vector<std::string> follows;
  for (const PathFollowRecord& follow : data.path_follows) {
    // The entry whose targets hold this one.
    std::uint32_t entry = 0;
    while (entry + 1 < data.constraints.size() &&
           data.constraints[entry].first_target + data.constraints[entry].target_count <= follow.constraint_target) {
      ++entry;
    }
    const ConstraintRecord& owner = data.constraints.at(entry);
    follows.push_back(inline_object({{"constraint", quoted(data.text(owner.id))},
                                     {"target", integer(follow.constraint_target - owner.first_target)},
                                     {"path", id_of(data, data.attachments, follow.attachment)}}));
  }
  return object({{"controls", array(controls, 2)}, {"pose_sets", array(sets, 2)}, {"path_follows", array(follows, 2)}},
                1);
}

std::string write_path_points(const CharacterData& data, std::uint32_t path) {
  const PathRecord& record = data.paths.at(path);
  std::vector<std::string> points;
  for (std::uint32_t index = 0; index < record.point_count; ++index) {
    const PathPointRecord& point = data.path_points.at(record.first_point + index);
    points.push_back("[" + number(point.x) + ", " + number(point.y) + ", " + number(point.length) + ", " +
                     number(point.tangent_x) + ", " + number(point.tangent_y) + "]");
  }
  return array(points, 3);
}

}  // namespace vecto_runtime::tools::control_json
