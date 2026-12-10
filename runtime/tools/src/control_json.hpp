#pragma once

// GAME-022: the JSON form of chunk CTRL: member "controls" (controls, pose sets, Path Follow
// paths), the points of a path attachment, and the names of control and pose tracks
// (runtime/spec/format.md, section "Controls, poses and paths"). Called by json_read.cpp and
// json_write.cpp.

#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto_runtime::tools::control_json {

using IdMap = std::unordered_map<std::string, std::uint32_t>;

struct Problem {
  const json::Value* at = nullptr;
  std::string message;
};

// Control ids and pose ids of the member, so that tracks may name them before it is read.
bool collect_ids(const json::Value& controls, IdMap& control_ids, IdMap& pose_ids, Problem& problem);

// The references the member uses.
struct References {
  const IdMap& nodes;
  const IdMap& slots;
  const IdMap& attachments;
  const IdMap& constraints;
  const IdMap& controls;
};

// Reads the member into `out` (controls, pose sets, poses, their targets and values, path
// follow records). Nodes, slots, attachments and constraints are read.
bool read(const json::Value& controls, const References& references, CharacterData& out, Problem& problem);

// Appends a path attachment's points (member "points") and its PathRecord (with `path`'s
// node and closed fields) to `out`.
bool read_path_points(const json::Value& points, const std::string& where, PathRecord path, CharacterData& out,
                      Problem& problem);

// The member's value, rendered as a top-level member value (depth 1); empty when CTRL is empty.
std::string write(const CharacterData& data);
// The points of path `path`, rendered for an attachment object at depth 2.
std::string write_path_points(const CharacterData& data, std::uint32_t path);

}  // namespace vecto_runtime::tools::control_json
