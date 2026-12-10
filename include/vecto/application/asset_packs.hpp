#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace vecto::application {
// Only sources permitting redistribution belong in the downloader catalog.
struct IconPackSource final {
  const char *id, *name, *website, *repository, *license_id, *npm_package, *package_license;
};
[[nodiscard]] std::span<const IconPackSource> icon_pack_sources();

struct AssetPackRelease final {
  std::string id;
  std::string name;
  std::string version;
  std::string revision;
  std::string website;
  std::string repository;
  std::string source_url;
  std::string source_git_hash;
  std::string license_url;
  std::string license_git_hash;
  std::string license_id;
  std::uint64_t download_bytes{};
  std::uint64_t asset_count{};
  std::string source_integrity{};  // SRI digest of the exact upstream archive.
  std::string supplemental_license{};
  std::uint64_t unpacked_bytes{};
  [[nodiscard]] std::uint64_t required_storage_bytes() const {
    return download_bytes + unpacked_bytes + asset_count * 16384;
  }
};

struct AssetPack final {
  AssetPackRelease release;
  std::filesystem::path directory;
  // Keep one previous revision until the next update: current grid/drag snapshots
  // may still refer to it while the newly published catalog reaches the UI.
  std::filesystem::path previous_directory;
  std::string retrieved_at;
  std::string source_sha256;
  std::string license_text;
  std::vector<std::string> removed_assets;
};

// Provenance travels with exported icons independently of an installed provider pack.
struct AssetAttribution final {
  AssetPackRelease release;
  std::string retrieved_at;
  std::string source_sha256;
  std::string license_text;
};

struct AssetPackIcon final {
  std::string key;
  std::string svg;
  std::string name{};
  std::string variant{};
};
}  // namespace vecto::application
