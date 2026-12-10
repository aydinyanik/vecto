#include "asset_library_archive.hpp"
#include "asset_library_internal.hpp"
#include "vecto/application/native_asset.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>

namespace vecto::application {
namespace {
using namespace asset_library_detail;
void organization(const std::filesystem::path& directory, const LibraryAsset& asset) {
  validate_asset_metadata(asset.organization, asset.categories);
  std::ostringstream text;
  text << "VECTO-ASSET-ORGANIZATION-1\n" << std::quoted(asset.organization.collection) << '\n'
       << asset.organization.favorite << '\n' << asset.organization.tags.size() << '\n';
  for (const auto& tag : asset.organization.tags) text << std::quoted(tag) << '\n';
  write_metadata(directory, "organization.info", text.str());
  text.str({}); text.clear();
  text << "VECTO-ASSET-CATEGORIES-1\n" << asset.categories.size() << '\n';
  for (const auto& category : asset.categories) text << std::quoted(category) << '\n';
  write_metadata(directory, "categories.info", text.str());
  if (!asset.variant.empty()) {
    text.str({}); text.clear();
    text << std::quoted(asset.variant) << '\n' << std::quoted(asset.variant_group) << '\n';
    write_metadata(directory, "variant.info", text.str());
  }
  if (asset.attribution) write_attribution(directory, *asset.attribution);
}
void validate_native(const LibraryAsset& asset, const std::filesystem::path& directory) {
  if (!asset.is_template()) return;
  core::Document document;
  if (asset.is_native_selection()) document = read_native_asset(asset.file).document;
  else if (const auto read = core::DocumentCodec::read(asset.file, document); !read.ok)
    throw std::runtime_error(read.message);
  for (const auto& reference : core::external_references(document)) {
    const auto path = core::reference_file_path(reference.locator).lexically_normal();
    const auto relative = path.lexically_relative(directory);
    if (relative.empty() || relative.is_absolute() || *relative.begin() == "..")
      throw std::runtime_error("A native library asset contains an unpackaged resource");
  }
}
}  // namespace

void AssetLibrary::export_library(const std::filesystem::path& file, const std::vector<std::string>& ids,
    const PreparePortableAsset& prepare, std::stop_token stop) const {
  if (ids.empty() || ids.size() > 100000 || !prepare) throw std::runtime_error("Select assets to export");
  check_exchange_cancelled(stop);
  const auto target = std::filesystem::absolute(file);
  const auto token = core::make_uuid_v7().text();
  ExchangeTemporary stage{target.parent_path() / ("." + token + ".library")};
  ExchangeTemporary archive{target.parent_path() / ("." + token + ".vectolib")};
  std::filesystem::create_directories(stage.path);
  const auto catalog = assets();
  const auto providers = packs();
  std::set<std::string> selected(ids.begin(), ids.end());
  std::uintmax_t staged_bytes{}, staged_files{};
  for (const auto& source : catalog) {
    if (!selected.erase(source.id)) continue;
    check_exchange_cancelled(stop);
    if (!source.available) throw std::runtime_error("Unavailable asset: " + source.name);
    auto asset = source;
    asset.id = core::make_uuid_v7().text(); asset.folder_id.clear();
    const auto directory = stage.path / asset.id;
    std::filesystem::create_directory(directory);
    auto extension = utf8(source.file.extension());
    std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == ".svgz") extension = ".svg";
    asset.file = directory / ("source" + extension);
    asset.resource_directory = ".";
    prepare(source, asset.file, stop);
    if (!std::filesystem::is_regular_file(asset.file)) throw std::runtime_error("Library source preparation failed");
    if (source.is_native_selection()) {
      write_native_asset_info(directory, read_native_asset_info(source.file.parent_path()));
      const auto preview = source.file.parent_path() / "preview.png";
      if (std::filesystem::is_regular_file(preview) && std::filesystem::file_size(preview) <= 16 * 1024 * 1024)
        std::filesystem::copy_file(preview, directory / "preview.png");
    }
    if (!source.pack_id.empty()) {
      const auto pack = std::ranges::find_if(providers, [&](const auto& value) { return value.release.id == source.pack_id; });
      if (pack == providers.end()) throw std::runtime_error("Missing icon provider attribution");
      asset.attribution = AssetAttribution{pack->release, pack->retrieved_at, pack->source_sha256, pack->license_text};
    }
    asset.pack_id.clear();
    validate_native(asset, directory);
    write_asset(directory, asset); organization(directory, asset);
    write_tagging(directory, asset.tagging);
    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory)) {
      check_exchange_cancelled(stop);
      if (entry.is_symlink()) throw std::runtime_error("Library resources must be regular files");
      if (entry.is_directory()) continue;
      if (!entry.is_regular_file() || ++staged_files > 250000 || entry.file_size() > 64ULL * 1024 * 1024 * 1024 - staged_bytes)
        throw std::runtime_error("Library pack exceeds the file or size limit");
      staged_bytes += entry.file_size();
    }
  }
  if (!selected.empty()) throw std::runtime_error("The selected assets are no longer in this library");
  write_library_archive(stage.path, archive.path, stop);
  check_exchange_cancelled(stop);
  replace_file(archive.path, target);
}

std::size_t AssetLibrary::import_library(const std::filesystem::path& file, std::stop_token stop) const {
  check_exchange_cancelled(stop);
  std::filesystem::create_directories(directory_);
  ExchangeTemporary stage{directory_ / ("." + core::make_uuid_v7().text() + ".library")};
  std::filesystem::create_directory(stage.path);
  read_library_archive(file, stage.path, stop);
  std::vector<std::pair<std::filesystem::path, std::filesystem::path>> publish;
  for (const auto& entry : std::filesystem::directory_iterator(stage.path)) {
    check_exchange_cancelled(stop);
    if (!entry.is_directory() || publish.size() >= 100000 || std::filesystem::exists(entry.path() / "watch.info"))
      throw std::runtime_error("Invalid library asset directory");
    auto asset = read_asset(entry.path());
    if (asset.resource_directory != "." || !asset.pack_id.empty() || !std::filesystem::is_regular_file(asset.file))
      throw std::runtime_error("Invalid portable library source");
    validate_native(asset, entry.path());
    const auto destination = directory_ / core::make_uuid_v7().text();
    asset.resource_directory = destination;
    write_asset(entry.path(), asset);
    if (asset.attribution) write_attribution(entry.path(), *asset.attribution);
    write_metadata(entry.path(), "revision.info", core::make_uuid_v7().text());
    publish.emplace_back(entry.path(), destination);
  }
  if (publish.empty()) throw std::runtime_error("This library pack contains no assets");
  // Only validated bundles enter the catalog. Roll back a failed/cancelled commit,
  // and never replace existing identities (including assets held by document undo).
  std::vector<std::filesystem::path> committed;
  try {
    for (const auto& [source, destination] : publish) {
      check_exchange_cancelled(stop);
      if (std::filesystem::exists(destination)) throw std::runtime_error("Library identity collision");
      std::filesystem::rename(source, destination); committed.push_back(destination);
    }
  } catch (...) {
    for (const auto& path : committed) { std::error_code ignored; std::filesystem::remove_all(path, ignored); }
    throw;
  }
  return publish.size();
}
}  // namespace vecto::application
