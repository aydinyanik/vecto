#pragma once

// GAME-034: the JSON form of chunks CLIP and PNTS (runtime/spec/format.md, section 23.5):
// members "clips", "bounds" and "attach_points", each written only when it holds a record.
// Called by json_read.cpp and json_write.cpp.

#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto_runtime::tools::clip_json {

using IdMap = std::unordered_map<std::string, std::uint32_t>;

struct Problem {
  const json::Value* at = nullptr;
  std::string message;
};

// Reads the members that are present (nullptr: absent) into the CLIP and PNTS tables of
// `out`, which must be empty. Clips come first in the shape table, then bounds.
bool read(const json::Value* clips, const json::Value* bounds, const json::Value* attach_points,
          const IdMap& node_ids, const IdMap& slot_ids, CharacterData& out, Problem& problem);

// The members for the document's top level, rendered for depth 1; empty when there is nothing.
std::vector<std::pair<std::string_view, std::string>> write(const CharacterData& data);

}  // namespace vecto_runtime::tools::clip_json
