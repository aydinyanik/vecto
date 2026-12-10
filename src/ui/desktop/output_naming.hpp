#pragma once
#include "vecto/core/output_intent.hpp"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::ui::desktop {
// Shared desktop/CLI UTF-8 naming boundary. Extensions and frame suffixes are separate.
// `{channel}` expands to a channel render's output name (procedural-materials.md 11; empty
// for an ordinary render). When a render writes several channels (`several_channels`) and
// `pattern` has no `{channel}`, `_{channel}` is appended, as frame numbers are.
[[nodiscard]] std::filesystem::path output_filename_stem(std::string_view artboard, std::string_view setting,
    std::string_view pattern, std::string_view channel = {}, bool several_channels = false);
// Why `pattern` cannot name an output file (unknown token, illegal character), or empty.
[[nodiscard]] std::string output_filename_error(std::string_view pattern);
// A bridge destination (a file, or a sequence prefix) for channel `channel`: `{channel}` in its
// filename expands to the channel's filename-safe name; otherwise, when the render writes
// several channels, `_<channel>` goes before the extension. Unchanged for an ordinary render.
[[nodiscard]] std::filesystem::path output_channel_destination(const std::filesystem::path& destination,
    std::string_view channel, bool several_channels, bool has_extension);

// The Render Settings destination path: folder, filename pattern and extension as one string,
// e.g. C:\Renders\{artboard}-{setting}.png. All parts are UTF-8.
struct OutputPathParts final {
  std::string directory;  // '/' separators; empty when the text names only a file
  std::string filename;   // the filename pattern without its extension
  std::string extension;  // lower case, without the dot; empty when none was typed
};
[[nodiscard]] OutputPathParts split_output_path(std::string_view text);
// Native separators; `directory` may be empty.
[[nodiscard]] std::string join_output_path(std::string_view directory, std::string_view filename,
                                           std::string_view extension);
// Extensions the destination picker offers, in menu order.
inline constexpr std::array<std::string_view, 8> kOutputExtensions{
    "png", "jpeg", "exr", "tiff", "svg", "pdf", "webm", "mp4"};
// `current` changed to write `extension` (also jpg and tif, and the FFmpeg container of an
// FFmpeg preset); unchanged when it already writes it; nullopt when no format writes it.
[[nodiscard]] std::optional<core::RasterExportPreset> preset_for_output_extension(
    core::RasterExportPreset current, std::string_view extension);
}  // namespace vecto::ui::desktop
