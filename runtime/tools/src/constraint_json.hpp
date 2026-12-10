#pragma once

// GAME-020: the JSON form of the constraint program, member "constraints"
// (runtime/spec/format.md, section "Constraints"). Called by json_read.cpp and json_write.cpp.

#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace vecto_runtime::tools {

using ConstraintIdMap = std::unordered_map<std::string, std::uint32_t>;

// Entry ids of the program, so that Strength tracks may name them before it is read.
bool collect_constraint_ids(const json::Value& constraints, ConstraintIdMap& ids, std::string& error);
// Reads the member into `out` (constraints, constraint targets, bone rests). Nodes are read.
bool read_constraint_json(const json::Value& constraints, const ConstraintIdMap& node_ids, CharacterData& out,
                          std::string& error);
// The member's value, rendered as a top-level member value (depth 1).
std::string write_constraint_json(const CharacterData& data);

}  // namespace vecto_runtime::tools