#pragma once
#include <string>
namespace vecto::core {
class Document;
struct Json;
// The Character Definitions as a JSON array (rig records, "characters").
[[nodiscard]] std::string encode_character_definitions(const Document&);
// After the nodes, constraint tags and custom properties exist.
[[nodiscard]] bool decode_character_definitions(Document&, const Json&, std::string& error);
}  // namespace vecto::core
