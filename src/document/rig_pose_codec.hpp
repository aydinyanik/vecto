#pragma once
#include <string>
namespace vecto::core {
class Document;
struct Json;
// The rig's root members: the Poses tags' Neutral and poses ("rig_poses") and the
// symmetric pairs ("rig_symmetry") and the Character Definitions ("characters"), each as ",\n  \"name\":[…]" (empty when none).
[[nodiscard]] std::string encode_rig_records(const Document&);
// After the constraint tags and custom properties: fills each listed Poses tag and
// restores the pairs, from the document's root object.
[[nodiscard]] bool decode_rig_records(Document&, const Json& root, std::string& error);
} // namespace vecto::core
