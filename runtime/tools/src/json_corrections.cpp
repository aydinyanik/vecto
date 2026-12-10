// GAME-013: the "corrections" member of the JSON form.
//
//   "corrections": {
//     "drivers": [{"kind": "rotation" | "stretch", "node": id, "reference": id or null, "rest": r}, ...],
//     "meshes": [{"attachment": id, "tolerance": t, "drift_max": d, "drift_p95": p,
//                 "sets": [{"drivers": [k] or [k0, k1],
//                           "samples": [[s, ...]] or [[s, ...], [s, ...]],
//                           "shapes": [{"scale": s, "deltas": [[vertex, dx, dy], ...]}, ...]}, ...]}, ...]}
//
// The tables are those of the CORR chunk in order, so a file converts to JSON and back
// without change.

#include "json_corrections.hpp"

#include "vecto_runtime_tools/number_text.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <initializer_list>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace vecto_runtime::tools::corrections_json {

namespace {

using json::Type;
using json::Value;
using IdMap = std::unordered_map<std::string, std::uint32_t>;

class Reader final {
 public:
  Reader(const IdMap& nodes, const IdMap& attachments, CharacterData& out)
      : nodes_(nodes), attachments_(attachments), out_(out) {}

  bool run(const Value& root) {
    const Value* drivers = nullptr;
    const Value* meshes = nullptr;
    if (!members(root, "corrections", {"drivers", "meshes"}, {&drivers, &meshes}) ||
        !array(*drivers, "corrections drivers") || !array(*meshes, "corrections meshes")) {
      return false;
    }
    for (std::size_t index = 0; index < drivers->items.size(); ++index) {
      if (!driver(drivers->items[index], "corrections driver " + std::to_string(index))) {
        return false;
      }
    }
    for (std::size_t index = 0; index < meshes->items.size(); ++index) {
      if (!mesh(meshes->items[index], "corrections mesh " + std::to_string(index))) {
        return false;
      }
    }
    return true;
  }

  const Value* at = nullptr;
  std::string message;

 private:
  bool fail(const Value& value, std::string text) {
    at = &value;
    message = std::move(text);
    return false;
  }

  // An object with exactly these members, all present.
  bool members(const Value& value, const std::string& where, std::initializer_list<std::string_view> names,
               std::initializer_list<const Value**> found) {
    if (value.type != Type::object) {
      return fail(value, where + " must be an object");
    }
    for (const auto& [name, member] : value.members) {
      if (std::find(names.begin(), names.end(), std::string_view(name)) == names.end()) {
        return fail(member, where + ": unknown member " + name);
      }
    }
    auto slot = found.begin();
    for (const std::string_view name : names) {
      const Value* member = nullptr;
      for (const auto& [key, item] : value.members) {
        if (key == name) {
          member = &item;
        }
      }
      if (member == nullptr) {
        return fail(value, where + ": member " + std::string(name) + " is missing");
      }
      **slot = member;
      ++slot;
    }
    return true;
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

  template <class Integer>
  bool integer(const Value& value, const std::string& where, Integer& out) {
    if (value.type != Type::number || value.text.find_first_of(".eE") != std::string::npos) {
      return fail(value, where + " must be an integer");
    }
    const char* begin = value.text.data();
    const char* end = begin + value.text.size();
    const auto result = std::from_chars(begin, end, out);
    if (result.ec != std::errc() || result.ptr != end) {
      return fail(value, where + " is out of range");
    }
    return true;
  }

  bool reference(const Value& value, const std::string& where, const IdMap& ids, bool nullable, std::uint32_t& out) {
    if (nullable && value.type == Type::null) {
      out = kNone;
      return true;
    }
    if (value.type != Type::string) {
      return fail(value, where + " must be an id" + (nullable ? " or null" : ""));
    }
    const auto found = ids.find(value.text);
    if (found == ids.end()) {
      return fail(value, where + ": unknown id " + value.text);
    }
    out = found->second;
    return true;
  }

  bool driver(const Value& value, const std::string& where) {
    const Value* kind = nullptr;
    const Value* node = nullptr;
    const Value* reference_value = nullptr;
    const Value* rest = nullptr;
    if (!members(value, where, {"kind", "node", "reference", "rest"}, {&kind, &node, &reference_value, &rest})) {
      return false;
    }
    CorrectionDriverRecord record{};
    if (kind->type != Type::string || (kind->text != "rotation" && kind->text != "stretch")) {
      return fail(*kind, where + " kind must be \"rotation\" or \"stretch\"");
    }
    record.kind = static_cast<std::uint32_t>(kind->text == "rotation" ? CorrectionDriverKind::rotation
                                                                      : CorrectionDriverKind::stretch);
    if (!reference(*node, where + " node", nodes_, false, record.node) ||
        !reference(*reference_value, where + " reference", nodes_, true, record.reference) ||
        !number(*rest, where + " rest", record.rest)) {
      return false;
    }
    out_.correction_drivers.push_back(record);
    return true;
  }

  bool mesh(const Value& value, const std::string& where) {
    const Value* attachment = nullptr;
    const Value* tolerance = nullptr;
    const Value* drift_max = nullptr;
    const Value* drift_p95 = nullptr;
    const Value* sets = nullptr;
    if (!members(value, where, {"attachment", "tolerance", "drift_max", "drift_p95", "sets"},
                 {&attachment, &tolerance, &drift_max, &drift_p95, &sets})) {
      return false;
    }
    CorrectedMeshRecord record{};
    std::uint32_t attachment_index = 0;
    if (!reference(*attachment, where + " attachment", attachments_, false, attachment_index)) {
      return false;
    }
    const AttachmentRecord& owner = out_.attachments[attachment_index];
    if (owner.kind != static_cast<std::uint32_t>(AttachmentKind::mesh)) {
      return fail(*attachment, where + " attachment must be a mesh attachment");
    }
    record.mesh = owner.data;
    if (!number(*tolerance, where + " tolerance", record.tolerance) ||
        !number(*drift_max, where + " drift_max", record.drift_max) ||
        !number(*drift_p95, where + " drift_p95", record.drift_p95) || !array(*sets, where + " sets")) {
      return false;
    }
    record.first_set = static_cast<std::uint32_t>(out_.correction_sets.size());
    for (std::size_t index = 0; index < sets->items.size(); ++index) {
      if (!set(sets->items[index], where + " set " + std::to_string(index))) {
        return false;
      }
    }
    record.set_count = static_cast<std::uint32_t>(out_.correction_sets.size()) - record.first_set;
    out_.corrected_meshes.push_back(record);
    return true;
  }

  bool set(const Value& value, const std::string& where) {
    const Value* drivers = nullptr;
    const Value* samples = nullptr;
    const Value* shapes = nullptr;
    if (!members(value, where, {"drivers", "samples", "shapes"}, {&drivers, &samples, &shapes}) ||
        !array(*drivers, where + " drivers") || !array(*samples, where + " samples") ||
        !array(*shapes, where + " shapes")) {
      return false;
    }
    const std::size_t pair = drivers->items.size();
    if ((pair != 1 && pair != 2) || samples->items.size() != pair) {
      return fail(*drivers, where + " has one or two drivers and one sample list per driver");
    }
    CorrectionSetRecord record{};
    record.driver_1 = kNone;
    if (!integer(drivers->items[0], where + " driver 0", record.driver_0) ||
        (pair == 2 && !integer(drivers->items[1], where + " driver 1", record.driver_1))) {
      return false;
    }
    record.first_sample = static_cast<std::uint32_t>(out_.correction_samples.size());
    for (std::size_t run = 0; run < pair; ++run) {
      const Value& list = samples->items[run];
      if (!array(list, where + " samples")) {
        return false;
      }
      for (const Value& item : list.items) {
        float sample = 0;
        if (!number(item, where + " sample", sample)) {
          return false;
        }
        out_.correction_samples.push_back(sample);
      }
      (run == 0 ? record.count_0 : record.count_1) = static_cast<std::uint32_t>(list.items.size());
    }
    record.first_shape = static_cast<std::uint32_t>(out_.correction_shapes.size());
    for (std::size_t index = 0; index < shapes->items.size(); ++index) {
      if (!shape(shapes->items[index], where + " shape " + std::to_string(index))) {
        return false;
      }
    }
    out_.correction_sets.push_back(record);
    return true;
  }

  bool shape(const Value& value, const std::string& where) {
    const Value* scale = nullptr;
    const Value* deltas = nullptr;
    if (!members(value, where, {"scale", "deltas"}, {&scale, &deltas}) || !array(*deltas, where + " deltas")) {
      return false;
    }
    CorrectionShapeRecord record{};
    if (!number(*scale, where + " scale", record.scale)) {
      return false;
    }
    record.first_delta = static_cast<std::uint32_t>(out_.correction_deltas.size());
    for (const Value& item : deltas->items) {
      CorrectionDeltaRecord delta{};
      if (!array(item, where + " delta", 3) || !integer(item.items[0], where + " delta vertex", delta.vertex) ||
          !integer(item.items[1], where + " delta dx", delta.dx) ||
          !integer(item.items[2], where + " delta dy", delta.dy)) {
        return false;
      }
      out_.correction_deltas.push_back(delta);
    }
    record.delta_count = static_cast<std::uint32_t>(deltas->items.size());
    out_.correction_shapes.push_back(record);
    return true;
  }

  const IdMap& nodes_;
  const IdMap& attachments_;
  CharacterData& out_;
};

// --- Writing ---------------------------------------------------------------------------

std::string number(float value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

std::string quoted(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      char escape[8];
      std::snprintf(escape, sizeof(escape), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
      out += escape;
    } else {
      out += c;
    }
  }
  return out + "\"";
}

std::string padding(int depth) {
  return std::string(static_cast<std::size_t>(depth) * 2, ' ');
}

std::string row(const std::vector<std::string>& items) {
  std::string out = "[";
  for (std::size_t index = 0; index < items.size(); ++index) {
    out += index > 0 ? ", " : "";
    out += items[index];
  }
  return out + "]";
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
    out += index > 0 ? ", " : "";
    out += "\"" + members[index].first + "\": " + members[index].second;
  }
  return out + "}";
}

std::string set_text(const CharacterData& data, const CorrectionSetRecord& set, int depth) {
  const bool pair = set.count_1 != 0;
  std::vector<std::string> drivers{std::to_string(set.driver_0)};
  if (pair) {
    drivers.push_back(std::to_string(set.driver_1));
  }
  std::vector<std::string> samples;
  for (std::uint32_t run = 0; run < (pair ? 2u : 1u); ++run) {
    const std::uint32_t first = set.first_sample + (run == 0 ? 0 : set.count_0);
    const std::uint32_t count = run == 0 ? set.count_0 : set.count_1;
    std::vector<std::string> values;
    for (std::uint32_t index = first; index < first + count; ++index) {
      values.push_back(number(data.correction_samples.at(index)));
    }
    samples.push_back(row(values));
  }
  const std::uint32_t shape_count = set.count_0 * (pair ? set.count_1 : 1u);
  std::vector<std::string> shapes;
  for (std::uint32_t index = set.first_shape; index < set.first_shape + shape_count; ++index) {
    const CorrectionShapeRecord& shape = data.correction_shapes.at(index);
    std::vector<std::string> deltas;
    for (std::uint32_t delta = shape.first_delta; delta < shape.first_delta + shape.delta_count; ++delta) {
      const CorrectionDeltaRecord& offset = data.correction_deltas.at(delta);
      deltas.push_back(row({std::to_string(offset.vertex), std::to_string(offset.dx), std::to_string(offset.dy)}));
    }
    shapes.push_back(inline_object({{"scale", number(shape.scale)}, {"deltas", row(deltas)}}));
  }
  return object({{"drivers", row(drivers)}, {"samples", row(samples)}, {"shapes", lines(shapes, depth + 1)}}, depth);
}

}  // namespace

bool read_corrections(const json::Value& corrections, const std::unordered_map<std::string, std::uint32_t>& node_ids,
                      const std::unordered_map<std::string, std::uint32_t>& attachment_ids, CharacterData& out,
                      const json::Value*& at, std::string& message) {
  Reader reader(node_ids, attachment_ids, out);
  if (!reader.run(corrections)) {
    at = reader.at;
    message = reader.message;
    return false;
  }
  return true;
}

std::string write_corrections(const CharacterData& data, int depth) {
  std::vector<std::string> node_ids;
  for (const NodeRecord& node : data.nodes) {
    node_ids.push_back(quoted(data.text(node.id)));
  }
  std::vector<std::string> mesh_ids(data.meshes.size(), "null");
  for (const AttachmentRecord& attachment : data.attachments) {
    if (attachment.kind == static_cast<std::uint32_t>(AttachmentKind::mesh) && attachment.data < mesh_ids.size()) {
      mesh_ids[attachment.data] = quoted(data.text(attachment.id));
    }
  }
  const auto id = [](const std::vector<std::string>& ids, std::uint32_t index) {
    return index < ids.size() ? ids[index] : std::string("null");
  };
  std::vector<std::string> drivers;
  for (const CorrectionDriverRecord& driver : data.correction_drivers) {
    const bool rotation = driver.kind == static_cast<std::uint32_t>(CorrectionDriverKind::rotation);
    drivers.push_back(inline_object({{"kind", rotation ? "\"rotation\"" : "\"stretch\""},
                                     {"node", id(node_ids, driver.node)},
                                     {"reference", id(node_ids, driver.reference)},
                                     {"rest", number(driver.rest)}}));
  }
  std::vector<std::string> meshes;
  for (const CorrectedMeshRecord& mesh : data.corrected_meshes) {
    std::vector<std::string> sets;
    for (std::uint32_t index = mesh.first_set; index < mesh.first_set + mesh.set_count; ++index) {
      sets.push_back(set_text(data, data.correction_sets.at(index), depth + 4));
    }
    meshes.push_back(object({{"attachment", id(mesh_ids, mesh.mesh)},
                             {"tolerance", number(mesh.tolerance)},
                             {"drift_max", number(mesh.drift_max)},
                             {"drift_p95", number(mesh.drift_p95)},
                             {"sets", lines(sets, depth + 3)}},
                            depth + 2));
  }
  return object({{"drivers", lines(drivers, depth + 1)}, {"meshes", lines(meshes, depth + 1)}}, depth);
}

}  // namespace vecto_runtime::tools::corrections_json
