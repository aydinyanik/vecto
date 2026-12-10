#pragma once
#include <string>
namespace vecto::core {
class Document;
struct Json;
// The document's custom properties as the root "custom_properties" array.
[[nodiscard]] std::string encode_custom_properties(const Document&);
[[nodiscard]] bool decode_custom_properties(Document&, const Json&, std::string& error);
} // namespace vecto::core
