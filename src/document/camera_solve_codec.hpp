#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
namespace vecto::core {
struct CameraSolve;
// A tracker's accepted camera solve as one compressed tracking resource (base64 text), and back
// (validated; throws on malformed or over-limit input).
[[nodiscard]] std::string encode_camera_solve(const CameraSolve&);
[[nodiscard]] std::shared_ptr<const CameraSolve> decode_camera_solve(std::string_view text);
// Derived results of another version (TRACK-004): a camera solve is recomputable analysis, so a payload
// of an older or unknown version is dropped on load (the tracker reports "solve again") instead of
// failing the document. Its version, or none for the current one; malformed data still throws.
[[nodiscard]] std::optional<std::uint64_t> camera_solve_other_version(std::string_view text);
} // namespace vecto::core
