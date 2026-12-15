#pragma once
// Saved project thumbnails. Dependency-free (standard library only): this file is
// also compiled into the Windows Explorer thumbnail handler (VectoThumbnails.dll).
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core::project_storage {

// A single-file project stores its thumbnail as this archive entry; a folder
// project stores it as a file of this name beside its Project.vecto.
inline constexpr std::string_view thumbnail_name = "Thumbnail.png";

// Upper bound for a stored thumbnail; larger entries are ignored when reading.
inline constexpr std::uint64_t max_thumbnail_bytes = 16ULL * 1024 * 1024;

// The PNG bytes of a project's saved thumbnail. Empty when the project has none,
// cannot be read or is not a Vecto project. Only seeks past other archive entries,
// so large projects are not read into memory.
[[nodiscard]] std::optional<std::string> read_thumbnail(const std::filesystem::path& project);

// The thumbnail entry of a single-file project read from its start. The stream must
// support relative seeking; the Explorer handler passes its IStream through this.
[[nodiscard]] std::optional<std::string> read_archive_thumbnail(std::istream& archive);

}  // namespace vecto::core::project_storage
