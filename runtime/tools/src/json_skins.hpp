#pragma once

// GAME-032: the "skins" member of the JSON form (runtime/spec/format.md, section 22 "Skins"):
// the SKNS chunk's skins with the frame each one shows per slot, and the name of every frame of
// every sequence attachment. The member is written only when SKNS holds a skin.

#include "json_value.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace vecto_runtime::tools::skins_json {

// Reads the "skins" object into `out` (its SKNS tables, which must be empty). `slot_ids` and
// `attachment_ids` map ids to slot and attachment indices; `out.attachments` and the sequence
// tables are complete. On failure `at` names the offending value and `message` the reason.
bool read_skins(const json::Value& skins, const std::unordered_map<std::string, std::uint32_t>& slot_ids,
                const std::unordered_map<std::string, std::uint32_t>& attachment_ids, CharacterData& out,
                const json::Value*& at, std::string& message);

// The "skins" object rendered for a member at `depth`.
std::string write_skins(const CharacterData& data, int depth);

}  // namespace vecto_runtime::tools::skins_json
