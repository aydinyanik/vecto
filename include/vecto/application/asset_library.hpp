#pragma once

#include "vecto/application/asset_packs.hpp"
#include "vecto/application/asset_tagging.hpp"
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core { class Document; }

namespace vecto::application {
struct NativeAsset;
struct PreparedLibraryAsset;

struct AssetOrganization final {
  std::string collection;
  std::vector<std::string> tags;
  bool favorite{};
  friend bool operator==(const AssetOrganization&, const AssetOrganization&) = default;
};

// Validate every proposed bulk edit before publishing any per-asset metadata.
void validate_asset_metadata(const AssetOrganization&, const std::vector<std::string>& categories);

// A local source library, independent of any open document. File identities stay
// stable when labels change; placement uses the ordinary SVG/image commands.
struct LibraryAsset final {
  std::string id;
  std::string name;
  std::filesystem::path file;
  // SVG relative resources retain their original resolution directory.
  std::filesystem::path resource_directory;
  AssetOrganization organization{};
  std::string folder_id{};  // Empty for library-owned copies; otherwise watched in place.
  bool available{true};
  std::string pack_id{};
  std::string variant{};
  std::string variant_group{};  // Provider identity, independent of a user-renamed label.
  std::vector<std::string> categories{};  // User paths, e.g. Shapes/Geometric; independent of collections.
  std::optional<AssetAttribution> attribution{};
  AssetTagging tagging{};
  [[nodiscard]] bool is_provider_icon() const { return !pack_id.empty() || attribution.has_value(); }
  [[nodiscard]] bool is_template() const;
  [[nodiscard]] bool is_native_selection() const;
};

struct AssetFolder final {
  std::string id;
  std::filesystem::path path;
  bool paused{};
  bool available{true};
};

class AssetLibrary final {
 public:
  explicit AssetLibrary(std::filesystem::path directory);
  [[nodiscard]] static bool supports(const std::filesystem::path& file);
  [[nodiscard]] const std::filesystem::path& directory() const { return directory_; }
  // Filesystem failures throw. Interrupted copies are never published as assets.
  [[nodiscard]] std::vector<LibraryAsset> assets() const;
  [[nodiscard]] LibraryAsset import_file(const std::filesystem::path&, std::stop_token = {}) const;
  [[nodiscard]] LibraryAsset save_template(const core::Document&, const std::string& name,
                                           std::stop_token = {}) const;
  [[nodiscard]] PreparedLibraryAsset prepare_selection(NativeAsset, const std::string& name,
      const AssetOrganization&, const std::vector<std::string>& categories,
      const std::function<std::vector<std::uint8_t>(NativeAsset&, const std::filesystem::path&, std::stop_token)>&,
      std::stop_token = {}) const;
  // Edit Asset: replaces the saved selection in `contents` (the folder holding its source.vecto
  // and selection.info) while keeping its identity, metadata and resources. A fresh revision
  // stops stale undo from overwriting the update. The old contents are restored on failure.
  static void replace_selection(const std::filesystem::path& contents, NativeAsset, const std::string& name,
      const std::function<std::vector<std::uint8_t>(NativeAsset&, const std::filesystem::path&, std::stop_token)>&,
      std::stop_token = {});
  void organize(const std::string& id, const AssetOrganization&) const;
  void categorize(const std::string& id, const std::vector<std::string>& categories) const;
  void rename(const std::string& id, const std::string& name) const;
  [[nodiscard]] LibraryAsset tagged_asset(const std::string& id) const;
  void record_tag_suggestions(const std::string& id, const AssetTagging&) const;
  void review_tag(const std::string& id, const std::string& tag, bool accepted) const;
  void remove(const std::string& id) const;
  [[nodiscard]] std::vector<AssetFolder> folders() const;
  [[nodiscard]] AssetFolder add_folder(const std::filesystem::path&) const;
  void pause_folder(const std::string& id, bool paused) const;
  void remove_folder(const std::string& id) const;
  // Serial catalog writer. Publishes incremental changes without touching source files
  // or organization metadata. Returned paths support notifications; rescans also work
  // without an OS watcher. An explicit rescan is allowed for a paused folder.
  [[nodiscard]] std::vector<std::filesystem::path> rescan_folder(const std::string& id,
      std::stop_token = {}, std::function<void(const LibraryAsset&)> updated = {}) const;
  [[nodiscard]] std::vector<AssetPackRelease> pack_catalog() const;
  void cache_pack_release(const AssetPackRelease&) const;
  [[nodiscard]] std::vector<AssetPack> packs() const;
  // Input artwork is self-contained SVG prepared by the provider adapter. Publish
  // the complete revision atomically; preserve retained identities and overrides.
  [[nodiscard]] AssetPack install_pack(AssetPack, const std::vector<AssetPackIcon>&,
      const std::filesystem::path& storage, std::stop_token = {},
      std::function<void(std::uint64_t, std::uint64_t)> progress = {}) const;
  void remove_pack(const std::string& id) const;

  // The adapter writes an editable source at the given target, collecting its
  // dependencies beneath target.parent_path(). Neither operation changes a document.
  using PreparePortableAsset = std::function<void(const LibraryAsset&, const std::filesystem::path&, std::stop_token)>;
  void export_library(const std::filesystem::path&, const std::vector<std::string>& ids,
      const PreparePortableAsset&, std::stop_token = {}) const;
  // Validate the entire pack before publishing fresh independent asset identities.
  [[nodiscard]] std::size_t import_library(const std::filesystem::path&, std::stop_token = {}) const;

 private:
  [[nodiscard]] std::filesystem::path asset_directory(const std::string& id) const;
  std::filesystem::path directory_;
};

}  // namespace vecto::application
