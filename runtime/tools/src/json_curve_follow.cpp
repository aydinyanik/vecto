// GAME-014: the "curve_follow" member of the JSON form.
//
//   "curve_follow": [{"node": id, "space": [a, b, c, d, tx, ty],
//                     "start_width": w, "end_width": w, "influence": i,
//                     "bones": [{"node": id, "rest": [x, y, angle, length], "pivot": [x, y], "length": l}, ...],
//                     "attachments": [{"attachment": id, "points": [[x, y], ...]}, ...]}, ...]

#include "json_curve_follow.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <string_view>
#include <system_error>
#include <utility>

namespace vecto_runtime::tools::curve_follow_json {

namespace {

using json::Type;
using json::Value;
using IdMap = std::unordered_map<std::string, std::uint32_t>;

class Reader final {
 public:
  Reader(const IdMap& node_ids, const IdMap& attachment_ids, CharacterData& out, const Value*& at,
         std::string& message)
      : node_ids_(node_ids), attachment_ids_(attachment_ids), out_(out), at_(at), message_(message) {}

  bool run(const Value& list) {
    if (!array(list, "curve_follow")) {
      return false;
    }
    for (std::size_t index = 0; index < list.items.size(); ++index) {
      if (!binding(list.items[index], "curve_follow[" + std::to_string(index) + "]")) {
        return false;
      }
    }
    // Followed meshes are stored in mesh order; their points follow in that order.
    std::stable_sort(pending_.begin(), pending_.end(),
                     [](const Pending& a, const Pending& b) { return a.mesh < b.mesh; });
    for (const Pending& followed : pending_) {
      out_.followed_meshes.push_back(FollowedMeshRecord{followed.mesh, followed.binding,
                                                        static_cast<std::uint32_t>(out_.follow_points.size()), 0});
      out_.follow_points.insert(out_.follow_points.end(), followed.points.begin(), followed.points.end());
    }
    return true;
  }

 private:
  struct Pending {
    std::uint32_t mesh = 0;
    std::uint32_t binding = 0;
    std::vector<FollowPointRecord> points;
  };

  bool fail(const Value& at, std::string message) {
    at_ = &at;
    message_ = std::move(message);
    return false;
  }

  bool array(const Value& value, const std::string& where, std::size_t count = 0) {
    if (value.type != Type::array) {
      return fail(value, where + " must be an array");
    }
    if (count != 0 && value.items.size() != count) {
      return fail(value, where + " must hold " + std::to_string(count) + " items");
    }
    return true;
  }

  // An object with exactly the members `names`; null members are looked up as missing.
  bool object(const Value& value, const std::string& where, std::initializer_list<std::string_view> names) {
    if (value.type != Type::object) {
      return fail(value, where + " must be an object");
    }
    for (const auto& [name, member] : value.members) {
      if (std::find(names.begin(), names.end(), std::string_view(name)) == names.end()) {
        return fail(member, where + ": unknown member " + name);
      }
    }
    for (const std::string_view name : names) {
      if (member(value, name) == nullptr) {
        return fail(value, where + ": member " + std::string(name) + " is missing");
      }
    }
    return true;
  }

  static const Value* member(const Value& value, std::string_view name) {
    for (const auto& [key, item] : value.members) {
      if (key == name) {
        return &item;
      }
    }
    return nullptr;
  }

  bool number(const Value& value, const std::string& where, double& out) {
    if (value.type != Type::number) {
      return fail(value, where + " must be a number");
    }
    const char* begin = value.text.data();
    const char* end = begin + value.text.size();
    const auto result = parse_decimal(begin, end, out);
    if (result.ec != std::errc() || result.ptr != end) {
      return fail(value, where + " is out of the 64-bit float range");
    }
    return true;
  }

  bool numbers(const Value& value, const std::string& where, double* out, std::size_t count) {
    if (!array(value, where, count)) {
      return false;
    }
    for (std::size_t index = 0; index < count; ++index) {
      if (!number(value.items[index], where, out[index])) {
        return false;
      }
    }
    return true;
  }

  bool reference(const Value& value, const std::string& where, const IdMap& ids, std::uint32_t& out) {
    if (value.type != Type::string) {
      return fail(value, where + " must be an id");
    }
    const auto found = ids.find(value.text);
    if (found == ids.end()) {
      return fail(value, where + ": unknown id " + value.text);
    }
    out = found->second;
    return true;
  }

  bool binding(const Value& value, const std::string& where) {
    if (!object(value, where, {"node", "space", "start_width", "end_width", "influence", "bones", "attachments"})) {
      return false;
    }
    FollowBindingRecord record{};
    double space[6] = {};
    if (!reference(*member(value, "node"), where + ".node", node_ids_, record.node) ||
        !numbers(*member(value, "space"), where + ".space", space, 6) ||
        !number(*member(value, "start_width"), where + ".start_width", record.start_width) ||
        !number(*member(value, "end_width"), where + ".end_width", record.end_width) ||
        !number(*member(value, "influence"), where + ".influence", record.influence)) {
      return false;
    }
    record.space_a = space[0];
    record.space_b = space[1];
    record.space_c = space[2];
    record.space_d = space[3];
    record.space_tx = space[4];
    record.space_ty = space[5];
    record.first_bone = static_cast<std::uint32_t>(out_.follow_bones.size());
    const Value& bones = *member(value, "bones");
    if (!array(bones, where + ".bones")) {
      return false;
    }
    for (std::size_t index = 0; index < bones.items.size(); ++index) {
      if (!bone(bones.items[index], where + ".bones[" + std::to_string(index) + "]")) {
        return false;
      }
    }
    record.bone_count = static_cast<std::uint32_t>(out_.follow_bones.size()) - record.first_bone;
    const auto binding_index = static_cast<std::uint32_t>(out_.follow_bindings.size());
    out_.follow_bindings.push_back(record);
    const Value& attachments = *member(value, "attachments");
    if (!array(attachments, where + ".attachments")) {
      return false;
    }
    for (std::size_t index = 0; index < attachments.items.size(); ++index) {
      if (!attachment(attachments.items[index], where + ".attachments[" + std::to_string(index) + "]", binding_index)) {
        return false;
      }
    }
    return true;
  }

  bool bone(const Value& value, const std::string& where) {
    if (!object(value, where, {"node", "rest", "pivot", "length"})) {
      return false;
    }
    FollowBoneRecord record{};
    double rest[4] = {};
    double pivot[2] = {};
    if (!reference(*member(value, "node"), where + ".node", node_ids_, record.node) ||
        !numbers(*member(value, "rest"), where + ".rest", rest, 4) ||
        !numbers(*member(value, "pivot"), where + ".pivot", pivot, 2) ||
        !number(*member(value, "length"), where + ".length", record.length)) {
      return false;
    }
    record.rest_x = rest[0];
    record.rest_y = rest[1];
    record.rest_angle = rest[2];
    record.rest_length = rest[3];
    record.pivot_x = pivot[0];
    record.pivot_y = pivot[1];
    out_.follow_bones.push_back(record);
    return true;
  }

  bool attachment(const Value& value, const std::string& where, std::uint32_t binding) {
    if (!object(value, where, {"attachment", "points"})) {
      return false;
    }
    std::uint32_t index = 0;
    if (!reference(*member(value, "attachment"), where + ".attachment", attachment_ids_, index)) {
      return false;
    }
    if (index >= out_.attachments.size() ||
        out_.attachments[index].kind != static_cast<std::uint32_t>(AttachmentKind::mesh)) {
      return fail(*member(value, "attachment"), where + ".attachment must be a mesh attachment");
    }
    Pending followed;
    followed.mesh = out_.attachments[index].data;
    followed.binding = binding;
    const Value& points = *member(value, "points");
    if (!array(points, where + ".points")) {
      return false;
    }
    for (const Value& row : points.items) {
      double xy[2] = {};
      if (!numbers(row, where + ".points", xy, 2)) {
        return false;
      }
      followed.points.push_back({xy[0], xy[1]});
    }
    pending_.push_back(std::move(followed));
    return true;
  }

  const IdMap& node_ids_;
  const IdMap& attachment_ids_;
  CharacterData& out_;
  const Value*& at_;
  std::string& message_;
  std::vector<Pending> pending_;
};

// --- Writing ---------------------------------------------------------------------------

std::string number(double value) {
  char buffer[40];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

std::string row(std::initializer_list<std::string> items) {
  std::string out = "[";
  bool first = true;
  for (const std::string& item : items) {
    if (!first) {
      out += ", ";
    }
    out += item;
    first = false;
  }
  return out + "]";
}

std::string padding(int depth) {
  return std::string(static_cast<std::size_t>(depth) * 2, ' ');
}

// A multi-line array of items already rendered for `depth` + 1, closing at `depth`.
std::string lines(const std::vector<std::string>& items, int depth) {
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

using Members = std::vector<std::pair<std::string, std::string>>;

std::string object(const Members& members, int depth) {
  std::string out = "{\n";
  for (std::size_t index = 0; index < members.size(); ++index) {
    out += padding(depth + 1) + "\"" + members[index].first + "\": " + members[index].second;
    out += index + 1 < members.size() ? ",\n" : "\n";
  }
  return out + padding(depth) + "}";
}

std::string inline_object(const Members& members) {
  std::string out = "{";
  for (std::size_t index = 0; index < members.size(); ++index) {
    out += "\"" + members[index].first + "\": " + members[index].second;
    if (index + 1 < members.size()) {
      out += ", ";
    }
  }
  return out + "}";
}

std::string id(const std::vector<std::string>& ids, std::uint32_t index) {
  return index < ids.size() ? ids[index] : std::string("null");
}

}  // namespace

bool read_curve_follow(const Value& list, const IdMap& node_ids, const IdMap& attachment_ids, CharacterData& out,
                       const Value*& at, std::string& message) {
  return Reader(node_ids, attachment_ids, out, at, message).run(list);
}

std::string write_curve_follow(const CharacterData& data, const std::vector<std::string>& node_ids,
                               const std::vector<std::string>& mesh_ids, int depth) {
  std::vector<std::string> items;
  for (std::uint32_t b = 0; b < data.follow_bindings.size(); ++b) {
    const FollowBindingRecord& binding = data.follow_bindings[b];
    std::vector<std::string> bones;
    for (std::uint32_t index = binding.first_bone;
         index < binding.first_bone + binding.bone_count && index < data.follow_bones.size(); ++index) {
      const FollowBoneRecord& bone = data.follow_bones[index];
      bones.push_back(inline_object({
          {"node", id(node_ids, bone.node)},
          {"rest", row({number(bone.rest_x), number(bone.rest_y), number(bone.rest_angle), number(bone.rest_length)})},
          {"pivot", row({number(bone.pivot_x), number(bone.pivot_y)})},
          {"length", number(bone.length)},
      }));
    }
    std::vector<std::string> attachments;
    for (const FollowedMeshRecord& followed : data.followed_meshes) {
      if (followed.binding != b || followed.mesh >= data.meshes.size()) {
        continue;
      }
      std::vector<std::string> points;
      const std::uint32_t count = data.meshes[followed.mesh].vertex_count;
      for (std::uint32_t index = followed.first_point;
           index < followed.first_point + count && index < data.follow_points.size(); ++index) {
        points.push_back(row({number(data.follow_points[index].x), number(data.follow_points[index].y)}));
      }
      const Members members{{"attachment", id(mesh_ids, followed.mesh)}, {"points", lines(points, depth + 4)}};
      attachments.push_back(object(members, depth + 3));
    }
    const Members members{
        {"node", id(node_ids, binding.node)},
        {"space", row({number(binding.space_a), number(binding.space_b), number(binding.space_c),
                       number(binding.space_d), number(binding.space_tx), number(binding.space_ty)})},
        {"start_width", number(binding.start_width)},
        {"end_width", number(binding.end_width)},
        {"influence", number(binding.influence)},
        {"bones", lines(bones, depth + 2)},
        {"attachments", lines(attachments, depth + 2)},
    };
    items.push_back(object(members, depth + 1));
  }
  return lines(items, depth);
}

}  // namespace vecto_runtime::tools::curve_follow_json
