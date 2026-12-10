#pragma once

// GAME-011: the "solve" member of the JSON form (runtime/spec/format.md, section "JSON
// form", Live Mesh): the SOLV chunk's bindings with their bones and solve meshes, each
// mesh with its vertices, triangles, outline edges, pin recipe and the mesh attachments it
// moves. The member is written only when SOLV holds a binding. Numbers of the binding
// space, bind matrices, vertices, pins and points are binary64 and written as the shortest
// text that reads back to the same double; stiffness is binary32.

#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto_runtime::tools::solve_json {

struct Problem {
  const json::Value* at = nullptr;
  std::string message;
};

// Reads the "solve" array into `out` (its SOLV tables, which must be empty). `node_ids` and
// `attachment_ids` map ids to node and attachment indices; `out.attachments` is complete.
bool read_solve(const json::Value& solve, const std::unordered_map<std::string, std::uint32_t>& node_ids,
                const std::unordered_map<std::string, std::uint32_t>& attachment_ids, CharacterData& out,
                Problem& problem);

// The "solve" array rendered for a member at `depth`. `node_ids` holds every node's id and
// `mesh_ids` every mesh record's attachment id, both already quoted.
std::string write_solve(const CharacterData& data, const std::vector<std::string>& node_ids,
                        const std::vector<std::string>& mesh_ids, int depth);

}  // namespace vecto_runtime::tools::solve_json
