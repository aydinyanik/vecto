#pragma once

// GAME-013: the "corrections" member of the JSON form (runtime/spec/format.md, section "JSON
// form", pose-driven corrections): the CORR chunk's drivers and corrected meshes, each mesh
// with its sets, samples and sparse shapes. Written only when CORR holds a corrected mesh,
// last. Floats are binary32, written as the shortest text that reads back to the same value.

#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace vecto_runtime::tools::corrections_json {

// Reads the "corrections" object into `out` (its CORR tables, which must be empty).
// `node_ids` and `attachment_ids` map ids to indices; `out.attachments` is complete. On
// failure `at` and `message` say where and why.
bool read_corrections(const json::Value& corrections, const std::unordered_map<std::string, std::uint32_t>& node_ids,
                      const std::unordered_map<std::string, std::uint32_t>& attachment_ids, CharacterData& out,
                      const json::Value*& at, std::string& message);

// The "corrections" object rendered for a member at `depth`.
std::string write_corrections(const CharacterData& data, int depth);

}  // namespace vecto_runtime::tools::corrections_json
