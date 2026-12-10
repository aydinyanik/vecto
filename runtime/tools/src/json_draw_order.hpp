#pragma once

// GAME-035: the "draw_order" member of the JSON form (runtime/spec/format.md, section 24):
//
//   "draw_order": [{"node": id, "offset": n} or {"slot": id, "offset": n}, ...]
//
// in the order the entries apply. Each entry's block (DORD first_slot, slot_count) follows
// from the hierarchy: the slot itself, or every slot at or below the node.

#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace vecto_runtime::tools::draw_order_json {

struct Problem {
  const json::Value* at = nullptr;
  std::string message;
};

using IdMap = std::unordered_map<std::string, std::uint32_t>;

// Appends the entries to out.draw_orders; needs out.nodes and out.slots read.
bool read(const json::Value& list, const IdMap& node_ids, const IdMap& slot_ids, CharacterData& out,
          Problem& problem);

// The member's value for an object at depth 1, or an empty string without entries.
std::string write(const CharacterData& data);

}  // namespace vecto_runtime::tools::draw_order_json
