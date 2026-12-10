// GAME-035: the "draw_order" member of the JSON form (json_draw_order.hpp).

#include "json_draw_order.hpp"

#include <algorithm>
#include <charconv>
#include <system_error>

namespace vecto_runtime::tools::draw_order_json {

namespace {

using json::Type;
using json::Value;

bool fail(Problem& problem, const Value& at, std::string message) {
  problem.at = &at;
  problem.message = std::move(message);
  return false;
}

bool below(const CharacterData& data, std::uint32_t slot, std::uint32_t node) {
  for (std::uint32_t at = data.slots[slot].node; at != kNone && at < data.nodes.size(); at = data.nodes[at].parent) {
    if (at == node) {
      return true;
    }
    if (data.nodes[at].parent != kNone && data.nodes[at].parent >= at) {
      return false;  // not parent-first; loading rejects the file
    }
  }
  return false;
}

std::string quoted(std::string_view text) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out = "\"";
  for (const char character : text) {
    const auto byte = static_cast<unsigned char>(character);
    if (character == '"' || character == '\\') {
      out += '\\';
      out += character;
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

bool read_entry(const Value& value, const std::string& where, const IdMap& node_ids, const IdMap& slot_ids,
                CharacterData& out, Problem& problem) {
  if (value.type != Type::object || value.members.size() != 2) {
    return fail(problem, value, where + " must be an object with 'node' or 'slot' and 'offset'");
  }
  DrawOrderRecord record{};
  const Value* target = nullptr;
  const Value* offset = nullptr;
  bool node = false;
  for (const auto& [name, item] : value.members) {
    if (name == "node" || name == "slot") {
      if (target != nullptr) {
        return fail(problem, item, where + " names both a node and a slot");
      }
      target = &item;
      node = name == "node";
    } else if (name == "offset") {
      offset = &item;
    } else {
      return fail(problem, item, where + ": unknown member '" + name + "'");
    }
  }
  if (target == nullptr || offset == nullptr) {
    return fail(problem, value, where + " needs 'node' or 'slot' and 'offset'");
  }
  if (target->type != Type::string) {
    return fail(problem, *target, where + ": the target must be an id");
  }
  const IdMap& ids = node ? node_ids : slot_ids;
  const auto found = ids.find(target->text);
  if (found == ids.end()) {
    return fail(problem, *target, where + ": no " + (node ? "node" : "slot") + " has the id '" + target->text + "'");
  }
  if (offset->type != Type::number || offset->text.find_first_of(".eE") != std::string::npos) {
    return fail(problem, *offset, where + ".offset must be a whole number");
  }
  const char* begin = offset->text.data();
  const char* end = begin + offset->text.size();
  const auto result = std::from_chars(begin, end, record.offset);
  if (result.ec != std::errc() || result.ptr != end) {
    return fail(problem, *offset, where + ".offset is out of range");
  }
  record.target = found->second;
  record.target_kind = static_cast<std::uint32_t>(node ? TargetKind::node : TargetKind::slot);
  if (!node) {
    record.first_slot = record.target;
    record.slot_count = 1;
  } else {
    // The block: from the first to the last slot at or below the node (loading checks that
    // nothing else lies between).
    std::uint32_t first = kNone;
    std::uint32_t last = 0;
    for (std::uint32_t slot = 0; slot < out.slots.size(); ++slot) {
      if (below(out, slot, record.target)) {
        first = std::min(first, slot);
        last = slot;
      }
    }
    record.first_slot = first == kNone ? 0 : first;
    record.slot_count = first == kNone ? 0 : last - first + 1;
  }
  out.draw_orders.push_back(record);
  return true;
}

}  // namespace

bool read(const Value& list, const IdMap& node_ids, const IdMap& slot_ids, CharacterData& out, Problem& problem) {
  if (list.type != Type::array) {
    return fail(problem, list, "draw_order must be an array");
  }
  for (std::size_t index = 0; index < list.items.size(); ++index) {
    if (!read_entry(list.items[index], "draw_order[" + std::to_string(index) + "]", node_ids, slot_ids, out,
                    problem)) {
      return false;
    }
  }
  return true;
}

std::string write(const CharacterData& data) {
  if (data.draw_orders.empty()) {
    return {};
  }
  std::string out = "[\n";
  for (std::size_t index = 0; index < data.draw_orders.size(); ++index) {
    const DrawOrderRecord& record = data.draw_orders[index];
    const bool node = record.target_kind == static_cast<std::uint32_t>(TargetKind::node);
    const std::uint32_t id = node ? data.nodes.at(record.target).id : data.slots.at(record.target).id;
    out += "    {" + quoted(node ? "node" : "slot") + ": " + quoted(data.text(id)) +
           ", \"offset\": " + std::to_string(record.offset) + "}";
    out += index + 1 < data.draw_orders.size() ? ",\n" : "\n";
  }
  return out + "  ]";
}

}  // namespace vecto_runtime::tools::draw_order_json
