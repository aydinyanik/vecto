#pragma once

#include "vecto/application/asset_library.hpp"
#include <cstdint>
#include <optional>

namespace vecto::application::asset_library_detail {
AssetTagging read_tagging(const std::filesystem::path&);
void write_tagging(const std::filesystem::path&, const AssetTagging&);
std::string utf8(const std::filesystem::path&);
// long_path() for library file operations: icon packs nest deep below the library folder.
// Stored paths keep their ordinary form; only file operations use this one.
std::filesystem::path io_path(const std::filesystem::path&);
std::filesystem::path path_of(const std::string&);
bool valid_name(const std::string&);
LibraryAsset read_asset(const std::filesystem::path& directory);
void write_asset(const std::filesystem::path& directory, const LibraryAsset&);
void write_metadata(const std::filesystem::path& directory, const char* filename, const std::string& text);
void replace_file(const std::filesystem::path& source, const std::filesystem::path& destination);
std::optional<AssetAttribution> read_attribution(const std::filesystem::path& directory);
void write_attribution(const std::filesystem::path& directory, const AssetAttribution&);

struct WatchedAsset final {
  std::string folder;
  std::string identity;
  std::uintmax_t size{};
  std::int64_t modified{};
  bool available{true};
  bool present{true};
  friend bool operator==(const WatchedAsset&, const WatchedAsset&) = default;
};
std::optional<WatchedAsset> read_watch(const std::filesystem::path& directory);
void write_watch(const std::filesystem::path& directory, const WatchedAsset&);
}  // namespace vecto::application::asset_library_detail
