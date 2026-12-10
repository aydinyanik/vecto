#include "vecto/application/asset_library.hpp"
#include "asset_library_internal.hpp"
#include "vecto/core/document_value_types.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>

namespace vecto::application {
namespace {
using namespace asset_library_detail;
bool key_valid(const std::string& value) {
  return !value.empty() && value.size() <= 160 && value.front() != '-' && value.back() != '-' &&
      value.find("--") == std::string::npos && std::ranges::all_of(value, [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
      });
}
bool hex_valid(const std::string& value, std::size_t size) {
  return value.size() == size && std::ranges::all_of(value, [](unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
  });
}
void validate_release(const AssetPackRelease& value) {
  const bool archive = !value.source_integrity.empty();
  if (!key_valid(value.id) || !valid_name(value.name) || !valid_name(value.version) ||
      !(hex_valid(value.revision, 40) || (archive && value.revision == value.source_integrity)) ||
      (!archive && (!hex_valid(value.source_git_hash, 40) || !hex_valid(value.license_git_hash, 40))) ||
      !valid_name(value.license_id) ||
      !value.website.starts_with("https://") || !value.repository.starts_with("https://") ||
      !value.source_url.starts_with("https://") || !value.license_url.starts_with("https://") ||
      (!archive && (value.download_bytes == 0 || value.asset_count == 0)) ||
      value.download_bytes > 64ULL * 1024 * 1024 || value.unpacked_bytes > 256ULL * 1024 * 1024 ||
      value.supplemental_license.size() > 1024 * 1024 ||
      (archive && (!(value.source_integrity.starts_with("sha512-") || value.source_integrity.starts_with("sha256-")) ||
          value.source_integrity.size() > 100)) || value.asset_count > 100000)
    throw std::invalid_argument("Invalid icon pack release metadata");
}
void write_release(std::ostream& out, const AssetPackRelease& value) {
  for (const auto* text : {&value.id, &value.name, &value.version, &value.revision, &value.website,
      &value.repository, &value.source_url, &value.source_git_hash, &value.license_url,
      &value.license_git_hash, &value.license_id}) out << std::quoted(*text) << '\n';
  out << value.download_bytes << ' ' << value.asset_count << ' ' << value.unpacked_bytes << '\n'
      << std::quoted(value.source_integrity) << '\n' << std::quoted(value.supplemental_license) << '\n';
}
AssetPackRelease read_release(std::istream& input) {
  AssetPackRelease result;
  for (auto* text : {&result.id, &result.name, &result.version, &result.revision, &result.website,
      &result.repository, &result.source_url, &result.source_git_hash, &result.license_url,
      &result.license_git_hash, &result.license_id}) input >> std::quoted(*text);
  input >> result.download_bytes >> result.asset_count >> result.unpacked_bytes
        >> std::quoted(result.source_integrity) >> std::quoted(result.supplemental_license);
  if (!input) throw std::runtime_error("Incomplete icon pack metadata");
  validate_release(result);
  return result;
}
void write_pack(const std::filesystem::path& directory, const AssetPack& pack) {
  std::ostringstream text;
  text << "VECTO-ASSET-PACK-2\n";
  write_release(text, pack.release);
  text << std::quoted(utf8(pack.directory)) << '\n' << std::quoted(utf8(pack.previous_directory)) << '\n'
       << std::quoted(pack.retrieved_at) << '\n' << std::quoted(pack.source_sha256) << '\n'
       << std::quoted(pack.license_text) << '\n' << pack.removed_assets.size() << '\n';
  for (const auto& key : pack.removed_assets) text << std::quoted(key) << '\n';
  write_metadata(directory, "pack.info", text.str());
}
AssetPack read_pack(const std::filesystem::path& directory) {
  std::ifstream input(directory / "pack.info", std::ios::binary);
  std::string signature, current, previous;
  if (!(input >> signature) || signature != "VECTO-ASSET-PACK-2")
    throw std::runtime_error("Invalid installed icon pack");
  AssetPack result;
  result.release = read_release(input);
  std::size_t removed{};
  input >> std::quoted(current) >> std::quoted(previous) >> std::quoted(result.retrieved_at)
        >> std::quoted(result.source_sha256) >> std::quoted(result.license_text) >> removed;
  if (!input || !hex_valid(result.source_sha256, 64) || result.license_text.empty() || removed > 100000)
    throw std::runtime_error("Incomplete installed icon pack");
  for (std::size_t i = 0; i < removed; ++i) {
    std::string key;
    if (!(input >> std::quoted(key)) || !key_valid(key)) throw std::runtime_error("Invalid removed icon identity");
    result.removed_assets.push_back(std::move(key));
  }
  result.directory = path_of(current);
  result.previous_directory = path_of(previous);
  return result;
}
void remove_owned_revision(const std::filesystem::path& path, const std::string& id) {
  if (path.empty()) return;
  const auto io = io_path(path);
  std::ifstream marker(io / ".vecto-pack");
  std::string owner;
  if (!(marker >> owner) || owner != id) return;
  marker.close();
  std::error_code ignored;
  std::filesystem::remove_all(io, ignored);
}
void check_cancelled(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Icon pack operation cancelled");
}
}  // namespace

namespace asset_library_detail {
void write_attribution(const std::filesystem::path& directory, const AssetAttribution& value) {
  validate_release(value.release);
  if (!hex_valid(value.source_sha256, 64) || !valid_name(value.retrieved_at) ||
      value.license_text.empty() || value.license_text.size() > 1024 * 1024)
    throw std::runtime_error("Invalid icon attribution");
  std::ostringstream text;
  text << "VECTO-ASSET-ATTRIBUTION-1\n";
  write_release(text, value.release);
  text << std::quoted(value.retrieved_at) << '\n' << std::quoted(value.source_sha256) << '\n'
       << std::quoted(value.license_text) << '\n';
  write_metadata(directory, "attribution.info", text.str());
  write_metadata(directory, "LICENSE", value.license_text);
}

std::optional<AssetAttribution> read_attribution(const std::filesystem::path& directory) {
  const auto file = io_path(directory) / "attribution.info";
  if (!std::filesystem::exists(file)) return {};
  if (std::filesystem::file_size(file) > 3 * 1024 * 1024) throw std::runtime_error("Oversized icon attribution");
  std::ifstream input(file, std::ios::binary);
  std::string signature;
  if (!(input >> signature) || signature != "VECTO-ASSET-ATTRIBUTION-1") throw std::runtime_error("Invalid icon attribution");
  AssetAttribution result;
  result.release = read_release(input);
  input >> std::quoted(result.retrieved_at) >> std::quoted(result.source_sha256) >> std::quoted(result.license_text);
  if (!input || !hex_valid(result.source_sha256, 64) || !valid_name(result.retrieved_at) ||
      result.license_text.empty() || result.license_text.size() > 1024 * 1024)
    throw std::runtime_error("Incomplete icon attribution");
  return result;
}
}  // namespace asset_library_detail

std::vector<AssetPackRelease> AssetLibrary::pack_catalog() const {
  std::vector<AssetPackRelease> result;
  if (!std::filesystem::exists(directory_ / ".packs")) return result;
  for (const auto& entry : std::filesystem::directory_iterator(directory_ / ".packs")) {
    if (!entry.is_directory() || !key_valid(utf8(entry.path().filename()))) continue;
    std::ifstream input(entry.path() / "catalog.info", std::ios::binary);
    std::string signature;
    if (input >> signature) {
      if (signature != "VECTO-PACK-CATALOG-2") throw std::runtime_error("Invalid icon pack catalog");
      result.push_back(read_release(input));
    }
  }
  return result;
}

void AssetLibrary::cache_pack_release(const AssetPackRelease& release) const {
  validate_release(release);
  const auto path = directory_ / ".packs" / release.id;
  std::filesystem::create_directories(path);
  std::ostringstream text;
  text << "VECTO-PACK-CATALOG-2\n";
  write_release(text, release);
  write_metadata(path, "catalog.info", text.str());
}

std::vector<AssetPack> AssetLibrary::packs() const {
  std::vector<AssetPack> result;
  if (!std::filesystem::exists(directory_ / ".packs")) return result;
  for (const auto& entry : std::filesystem::directory_iterator(directory_ / ".packs")) {
    if (entry.is_directory() && key_valid(utf8(entry.path().filename())) &&
        std::filesystem::exists(entry.path() / "pack.info")) result.push_back(read_pack(entry.path()));
  }
  return result;
}

AssetPack AssetLibrary::install_pack(AssetPack pack, const std::vector<AssetPackIcon>& icons,
    const std::filesystem::path& storage, std::stop_token stop,
    std::function<void(std::uint64_t, std::uint64_t)> progress) const {
  validate_release(pack.release);
  if (storage.empty() || !hex_valid(pack.source_sha256, 64) || pack.license_text.empty() ||
      pack.license_text.size() > 1024 * 1024 || !valid_name(pack.retrieved_at) ||
      icons.empty() || icons.size() != pack.release.asset_count) throw std::invalid_argument("Incomplete icon pack payload");
  check_cancelled(stop);
  std::set<std::string> keys;
  std::uint64_t bytes{};
  for (const auto& icon : icons) {
    if (!key_valid(icon.key) || !keys.insert(icon.key).second || icon.svg.empty() || icon.svg.size() > 1024 * 1024 ||
        (!icon.name.empty() && !valid_name(icon.name)) || (!icon.variant.empty() && !valid_name(icon.variant)))
      throw std::invalid_argument("Invalid or duplicate icon in pack");
    bytes += icon.svg.size();
    if (bytes > 128ULL * 1024 * 1024) throw std::invalid_argument("Icon pack artwork exceeds the size limit");
  }
  const auto root = std::filesystem::absolute(storage).lexically_normal() / ".vecto-icon-packs" / pack.release.id;
  std::filesystem::create_directories(root);
  if (std::filesystem::space(root).available < std::max(pack.release.required_storage_bytes(), bytes + icons.size() * 16384))
    throw std::runtime_error("Not enough free space to prepare the icon pack");
  std::optional<AssetPack> old;
  for (const auto& installed : packs()) if (installed.release.id == pack.release.id) old = installed;
  const auto revision = core::make_uuid_v7().text();
  // Staging is never stored, so it is built in the long-path form for file operations.
  const auto staging = io_path(root) / ("." + revision + ".install");
  const auto destination = root / revision;
  if (!std::filesystem::create_directory(staging)) throw std::runtime_error("Could not stage icon pack");
  pack.directory = destination;
  pack.previous_directory = old ? old->directory : std::filesystem::path{};
  pack.removed_assets.clear();
  const auto prefix = "pack-" + pack.release.id + "--";
  try {
    write_metadata(staging, ".vecto-pack", pack.release.id);
    write_metadata(staging, "LICENSE", pack.license_text);
    std::uint64_t completed{};
    for (const auto& icon : icons) {
      check_cancelled(stop);
      const auto id = prefix + icon.key;
      const auto directory = staging / id;
      std::filesystem::create_directory(directory);
      LibraryAsset asset{id, icon.name.empty() ? icon.key : icon.name, destination / id / "source.svg", destination / id};
      asset.variant = icon.variant;
      asset.variant_group = icon.name.empty() ? icon.key : icon.name;
      if (!icon.variant.empty()) {
        std::ostringstream variant;
        variant << std::quoted(icon.variant) << '\n' << std::quoted(asset.variant_group) << '\n';
        write_metadata(directory, "variant.info", variant.str());
      }
      if (old && std::filesystem::exists(io_path(old->directory) / id / "asset.info")) {
        const auto previous = read_asset(old->directory / id);
        asset.name = previous.name;
        for (const auto* filename : {"organization.info", "categories.info", "tagging.info"}) {
          const auto metadata = io_path(old->directory) / id / filename;
          if (std::filesystem::exists(metadata)) std::filesystem::copy_file(metadata, directory / filename);
        }
      }
      write_metadata(directory, "source.svg", icon.svg);
      write_asset(directory, asset);
      if (progress) progress(++completed, icons.size());
    }
    if (old) for (const auto& entry : std::filesystem::directory_iterator(io_path(old->directory))) {
      const auto name = utf8(entry.path().filename());
      if (entry.is_directory() && name.starts_with(prefix) && !keys.contains(name.substr(prefix.size())))
        pack.removed_assets.push_back(name.substr(prefix.size()));
    }
    check_cancelled(stop);
    std::filesystem::rename(staging, io_path(destination));
    const auto catalog = directory_ / ".packs" / pack.release.id;
    std::filesystem::create_directories(catalog);
    check_cancelled(stop);
    write_pack(catalog, pack);  // The only publication point; the old pack remains live until here.
  } catch (...) {
    std::error_code ignored;
    std::filesystem::remove_all(staging, ignored);
    remove_owned_revision(destination, pack.release.id);
    throw;
  }
  if (old) remove_owned_revision(old->previous_directory, pack.release.id);
  return pack;
}

void AssetLibrary::remove_pack(const std::string& id) const {
  if (!key_valid(id)) throw std::invalid_argument("Invalid icon pack identity");
  const auto catalog = directory_ / ".packs" / id;
  if (!std::filesystem::exists(catalog / "pack.info")) return;
  const auto pack = read_pack(catalog);
  std::filesystem::remove(catalog / "pack.info");
  remove_owned_revision(pack.directory, id);
  remove_owned_revision(pack.previous_directory, id);
}
}  // namespace vecto::application
