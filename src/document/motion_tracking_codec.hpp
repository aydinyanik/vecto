#pragma once
#include <string>
#include <string_view>
namespace vecto::core {
class Document;
struct Json;
[[nodiscard]] std::string encode_motion_trackers(const Document&);
[[nodiscard]] bool decode_motion_trackers(Document&, const Json&, std::string& error);
// A tracking resource of raw bytes as zstd-compressed base64 text (accounted, budget-limited), and back.
[[nodiscard]] std::string encode_tracking_blob(std::string raw);
[[nodiscard]] std::string decode_tracking_blob(std::string_view text);
} // namespace vecto::core
