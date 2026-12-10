#pragma once

// GAME-033: the members of a sequence attachment in the JSON form (runtime/spec/format.md,
// section "JSON form", sequence attachments) that json_read.cpp and json_write.cpp do not
// handle themselves: "setup_frame" and "frames".

#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto_runtime::tools::sequence_json {

struct Problem {
  const json::Value* at = nullptr;
  std::string message;
};

// Appends the sequence's frames and its SequenceRecord (with `sequence`'s rotate, scale
// and color) to `out`. `setup_frame` is a frame index or null; `frames` is an array of
// {"region": id or null, "x": number, "y": number}.
bool read_sequence(const json::Value& setup_frame, const json::Value& frames,
                   const std::unordered_map<std::string, std::uint32_t>& region_ids, const std::string& where,
                   SequenceRecord sequence, CharacterData& out, Problem& problem);

// The "setup_frame" and "frames" members of sequence `sequence`, rendered for an object at
// `depth`: one frame object per line.
std::vector<std::pair<std::string_view, std::string>> write_sequence_members(const CharacterData& data,
                                                                             std::uint32_t sequence, int depth);

}  // namespace vecto_runtime::tools::sequence_json
