// GAME-034: the JSON form of clips, bounds and attach points.
//
//   "clips":  [{"id", "name", "node": id, "fill_rule": "non_zero" | "even_odd",
//               "slots": [slot id, ...], "contours": [[x, y, x, y, ...], ...]}, ...]
//   "bounds": [{"id", "name", "node": id, "fill_rule", "contours"}, ...]
//   "attach_points": [{"id", "name", "node": id}, ...]
//
// One contour per line; floats are binary32, written as the shortest text that reads back.

#include "clip_json.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include <charconv>
#include <initializer_list>
#include <system_error>

namespace vecto_runtime::tools::clip_json {

namespace {

using json::Type;
using json::Value;

bool fail(Problem& problem, const Value& at, std::string message) {
  problem.at = &at;
  problem.message = std::move(message);
  return false;
}

const Value* member(const Value& object, std::string_view key) {
  for (const auto& [name, value] : object.members) {
    if (name == key) {
      return &value;
    }
  }
  return nullptr;
}

// Exactly the members `keys`, all present.
bool exact_members(const Value& value, std::initializer_list<std::string_view> keys, const std::string& where,
                   Problem& problem) {
  if (value.type != Type::object) {
    return fail(problem, value, where + " must be an object");
  }
  for (const auto& [name, item] : value.members) {
    bool known = false;
    for (const std::string_view key : keys) {
      known = known || name == key;
    }
    if (!known) {
      return fail(problem, item, where + ": unknown member '" + name + "'");
    }
  }
  for (const std::string_view key : keys) {
    if (member(value, key) == nullptr) {
      return fail(problem, value, where + " needs member '" + std::string(key) + "'");
    }
  }
  return true;
}

bool text(const Value& value, const std::string& where, CharacterData& out, std::uint32_t& index,
          Problem& problem) {
  if (value.type != Type::string) {
    return fail(problem, value, where + " must be a string");
  }
  index = out.intern(value.text);
  return true;
}

bool reference(const Value& value, const IdMap& ids, const std::string& where, std::uint32_t& index,
               Problem& problem) {
  if (value.type != Type::string) {
    return fail(problem, value, where + " must be an id");
  }
  const auto found = ids.find(value.text);
  if (found == ids.end()) {
    return fail(problem, value, where + ": no element has the id '" + value.text + "'");
  }
  index = found->second;
  return true;
}

bool number(const Value& value, const std::string& where, float& out, Problem& problem) {
  if (value.type != Type::number) {
    return fail(problem, value, where + " must be a number");
  }
  const char* begin = value.text.data();
  const char* end = begin + value.text.size();
  const auto result = parse_decimal(begin, end, out);
  if (result.ec != std::errc() || result.ptr != end) {
    return fail(problem, value, where + " is out of the 32-bit float range");
  }
  return true;
}

bool fill_rule(const Value& value, const std::string& where, std::uint32_t& out, Problem& problem) {
  if (value.type == Type::string && value.text == "non_zero") {
    out = static_cast<std::uint32_t>(ShapeFillRule::non_zero);
    return true;
  }
  if (value.type == Type::string && value.text == "even_odd") {
    out = static_cast<std::uint32_t>(ShapeFillRule::even_odd);
    return true;
  }
  return fail(problem, value, where + " must be \"non_zero\" or \"even_odd\"");
}

bool contours(const Value& value, const std::string& where, ShapeRecord& shape, CharacterData& out,
              Problem& problem) {
  if (value.type != Type::array) {
    return fail(problem, value, where + " must be an array");
  }
  shape.first_contour = static_cast<std::uint32_t>(out.shape_contours.size());
  shape.contour_count = static_cast<std::uint32_t>(value.items.size());
  for (std::size_t index = 0; index < value.items.size(); ++index) {
    const Value& contour = value.items[index];
    const std::string at = where + "[" + std::to_string(index) + "]";
    if (contour.type != Type::array || contour.items.size() % 2 != 0) {
      return fail(problem, contour, at + " must be an array of x, y pairs");
    }
    ShapeContourRecord record{static_cast<std::uint32_t>(out.shape_points.size()),
                              static_cast<std::uint32_t>(contour.items.size() / 2)};
    for (std::size_t point = 0; point < contour.items.size(); point += 2) {
      ShapePointRecord xy{};
      if (!number(contour.items[point], at, xy.x, problem) || !number(contour.items[point + 1], at, xy.y, problem)) {
        return false;
      }
      out.shape_points.push_back(xy);
    }
    out.shape_contours.push_back(record);
  }
  return true;
}

bool read_shapes(const Value& list, ShapeKind kind, const IdMap& node_ids, const IdMap& slot_ids,
                 CharacterData& out, Problem& problem) {
  const bool clip = kind == ShapeKind::clip;
  const std::string what = clip ? "clips" : "bounds";
  if (list.type != Type::array) {
    return fail(problem, list, what + " must be an array");
  }
  for (std::size_t index = 0; index < list.items.size(); ++index) {
    const Value& item = list.items[index];
    const std::string where = what + "[" + std::to_string(index) + "]";
    const bool known = clip ? exact_members(item, {"id", "name", "node", "fill_rule", "slots", "contours"}, where,
                                            problem)
                            : exact_members(item, {"id", "name", "node", "fill_rule", "contours"}, where, problem);
    if (!known) {
      return false;
    }
    ShapeRecord shape{};
    shape.kind = static_cast<std::uint32_t>(kind);
    shape.first_slot = static_cast<std::uint32_t>(out.clip_slots.size());
    if (!text(*member(item, "id"), where + ".id", out, shape.id, problem) ||
        !text(*member(item, "name"), where + ".name", out, shape.name, problem) ||
        !reference(*member(item, "node"), node_ids, where + ".node", shape.node, problem) ||
        !fill_rule(*member(item, "fill_rule"), where + ".fill_rule", shape.fill_rule, problem) ||
        !contours(*member(item, "contours"), where + ".contours", shape, out, problem)) {
      return false;
    }
    if (clip) {
      const Value& slots = *member(item, "slots");
      if (slots.type != Type::array) {
        return fail(problem, slots, where + ".slots must be an array");
      }
      for (std::size_t entry = 0; entry < slots.items.size(); ++entry) {
        ClipSlotRecord record{};
        if (!reference(slots.items[entry], slot_ids, where + ".slots[" + std::to_string(entry) + "]", record.slot,
                       problem)) {
          return false;
        }
        out.clip_slots.push_back(record);
      }
      shape.slot_count = static_cast<std::uint32_t>(slots.items.size());
    }
    out.shapes.push_back(shape);
  }
  return true;
}

bool read_points(const Value& list, const IdMap& node_ids, CharacterData& out, Problem& problem) {
  if (list.type != Type::array) {
    return fail(problem, list, "attach_points must be an array");
  }
  for (std::size_t index = 0; index < list.items.size(); ++index) {
    const Value& item = list.items[index];
    const std::string where = "attach_points[" + std::to_string(index) + "]";
    if (!exact_members(item, {"id", "name", "node"}, where, problem)) {
      return false;
    }
    AttachPointRecord point{};
    if (!text(*member(item, "id"), where + ".id", out, point.id, problem) ||
        !text(*member(item, "name"), where + ".name", out, point.name, problem) ||
        !reference(*member(item, "node"), node_ids, where + ".node", point.node, problem)) {
      return false;
    }
    out.attach_points.push_back(point);
  }
  return true;
}

std::string number_text(float value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

std::string quoted(std::string_view value) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out = "\"";
  for (const char character : value) {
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
  out += '"';
  return out;
}

std::string padding(int depth) {
  return std::string(static_cast<std::size_t>(depth) * 2, ' ');
}

// A list of items already rendered for `depth` + 1.
std::string list(const std::vector<std::string>& items, int depth) {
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

std::string write_shape(const CharacterData& data, const ShapeRecord& shape, int depth) {
  const int inner = depth + 1;
  std::string out = "{\n";
  out += padding(inner) + "\"id\": " + quoted(data.text(shape.id)) + ",\n";
  out += padding(inner) + "\"name\": " + quoted(data.text(shape.name)) + ",\n";
  out += padding(inner) + "\"node\": " + quoted(data.text(data.nodes.at(shape.node).id)) + ",\n";
  const bool even_odd = shape.fill_rule == static_cast<std::uint32_t>(ShapeFillRule::even_odd);
  out += padding(inner) + "\"fill_rule\": " + (even_odd ? "\"even_odd\"" : "\"non_zero\"") + ",\n";
  if (shape.kind == static_cast<std::uint32_t>(ShapeKind::clip)) {
    std::string slots = "[";
    for (std::uint32_t entry = 0; entry < shape.slot_count; ++entry) {
      if (entry > 0) {
        slots += ", ";
      }
      slots += quoted(data.text(data.slots.at(data.clip_slots.at(shape.first_slot + entry).slot).id));
    }
    out += padding(inner) + "\"slots\": " + slots + "],\n";
  }
  std::vector<std::string> contours;
  for (std::uint32_t index = 0; index < shape.contour_count; ++index) {
    const ShapeContourRecord& contour = data.shape_contours.at(shape.first_contour + index);
    std::string points = "[";
    for (std::uint32_t point = 0; point < contour.point_count; ++point) {
      const ShapePointRecord& xy = data.shape_points.at(contour.first_point + point);
      if (point > 0) {
        points += ", ";
      }
      points += number_text(xy.x) + ", " + number_text(xy.y);
    }
    contours.push_back(points + "]");
  }
  out += padding(inner) + "\"contours\": " + list(contours, inner) + "\n";
  return out + padding(depth) + "}";
}

}  // namespace

bool read(const Value* clips, const Value* bounds, const Value* attach_points, const IdMap& node_ids,
          const IdMap& slot_ids, CharacterData& out, Problem& problem) {
  return (clips == nullptr || read_shapes(*clips, ShapeKind::clip, node_ids, slot_ids, out, problem)) &&
         (bounds == nullptr || read_shapes(*bounds, ShapeKind::bounds, node_ids, slot_ids, out, problem)) &&
         (attach_points == nullptr || read_points(*attach_points, node_ids, out, problem));
}

std::vector<std::pair<std::string_view, std::string>> write(const CharacterData& data) {
  std::vector<std::pair<std::string_view, std::string>> members;
  for (const ShapeKind kind : {ShapeKind::clip, ShapeKind::bounds}) {
    std::vector<std::string> items;
    for (const ShapeRecord& shape : data.shapes) {
      if (shape.kind == static_cast<std::uint32_t>(kind)) {
        items.push_back(write_shape(data, shape, 2));
      }
    }
    if (!items.empty()) {
      members.emplace_back(kind == ShapeKind::clip ? "clips" : "bounds", list(items, 1));
    }
  }
  if (!data.attach_points.empty()) {
    std::vector<std::string> items;
    for (const AttachPointRecord& point : data.attach_points) {
      items.push_back("{\"id\": " + quoted(data.text(point.id)) + ", \"name\": " + quoted(data.text(point.name)) +
                      ", \"node\": " + quoted(data.text(data.nodes.at(point.node).id)) + "}");
    }
    members.emplace_back("attach_points", list(items, 1));
  }
  return members;
}

}  // namespace vecto_runtime::tools::clip_json
