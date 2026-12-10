#pragma once
#include <string>
namespace vecto::core {
class Document;
struct Json;
// The document's character templates as a JSON array (rig records, "character_templates").
[[nodiscard]] std::string encode_character_templates(const Document&);
[[nodiscard]] bool decode_character_templates(Document&, const Json&, std::string& error);
}  // namespace vecto::core
