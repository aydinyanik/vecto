#pragma once

// GAME-010: the arrays of a mesh attachment in the JSON form (runtime/spec/format.md,
// section "JSON form", mesh attachments): "vertices", "triangles", "bones", "weights".
// json_read.cpp and json_write.cpp read and write the other members.

#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto_runtime::tools::mesh_json {

struct Problem {
  const json::Value* at = nullptr;
  std::string message;
};

// Appends the mesh's vertices and triangles, its MeshRecord (with `mesh`'s region,
// node and color) and, when `bones` is not empty, its skin, bones and weights to `out`.
bool read_mesh(const json::Value& vertices, const json::Value& triangles, const json::Value& bones,
               const json::Value& weights, const std::unordered_map<std::string, std::uint32_t>& node_ids,
               const std::string& where, MeshRecord mesh, CharacterData& out, Problem& problem);

// The four array members of mesh `mesh`, rendered for an object at `depth`;
// `node_ids` holds every node's id, already quoted.
std::vector<std::pair<std::string_view, std::string>> write_mesh_arrays(const CharacterData& data,
                                                                        std::uint32_t mesh,
                                                                        const std::vector<std::string>& node_ids,
                                                                        int depth);

}  // namespace vecto_runtime::tools::mesh_json
