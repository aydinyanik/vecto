#pragma once

// GAME-014: the "curve_follow" member of the JSON form (runtime/spec/format.md, section
// "Curve Follow"): the CFOL chunk's bindings with their route bones and the mesh
// attachments each one moves. The member is written only when CFOL holds a binding. All
// numbers are binary64, written as the shortest text that reads back to the same double.

#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto_runtime::tools::curve_follow_json {

// Reads the "curve_follow" array into `out` (its CFOL tables, which must be empty).
// `node_ids` and `attachment_ids` map ids to node and attachment indices; `out.attachments`
// is complete. On failure `at` names the offending value and `message` the reason.
bool read_curve_follow(const json::Value& list, const std::unordered_map<std::string, std::uint32_t>& node_ids,
                       const std::unordered_map<std::string, std::uint32_t>& attachment_ids, CharacterData& out,
                       const json::Value*& at, std::string& message);

// The "curve_follow" array rendered for a member at `depth`. `node_ids` holds every node's
// id and `mesh_ids` every mesh record's attachment id, both already quoted.
std::string write_curve_follow(const CharacterData& data, const std::vector<std::string>& node_ids,
                               const std::vector<std::string>& mesh_ids, int depth);

}  // namespace vecto_runtime::tools::curve_follow_json
