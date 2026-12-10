#include "vecto/application/asset_library.hpp"
#include "vecto/application/native_asset.hpp"
#include "vecto/application/native_asset_kind.hpp"
#include "asset_library_internal.hpp"
#include "vecto/application/long_path.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vecto::application {
namespace asset_library_detail {
constexpr std::uintmax_t max_source_bytes = 1152ULL * 1024 * 1024;

std::filesystem::path io_path(const std::filesystem::path& path) { return long_path(path); }

std::string utf8(const std::filesystem::path& path) {
  const auto value = path.u8string();
  return {value.begin(), value.end()};
}

std::filesystem::path path_of(const std::string& value) {
  return std::filesystem::path(std::u8string(value.begin(), value.end()));
}

std::string extension(const std::filesystem::path& path) {
  auto value = utf8(path.extension());
  std::ranges::transform(value, value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

bool valid_name(const std::string& name) {
  return !name.empty() && name.size() <= 512 &&
      std::ranges::none_of(name, [](unsigned char c) { return c < 32 || c == 127; }) &&
      std::ranges::any_of(name, [](unsigned char c) { return !std::isspace(c); });
}

void validate(const AssetOrganization& value) {
  if ((!value.collection.empty() && !valid_name(value.collection)) || value.tags.size() > 64 ||
      std::ranges::any_of(value.tags, [](const auto& tag) { return !valid_name(tag) || tag.size() > 128; }))
    throw std::invalid_argument("Use a printable collection name and at most 64 tags of 128 bytes each");
}

void validate_categories(const std::vector<std::string>& values) {
  if (values.size() > 64) throw std::invalid_argument("Use at most 64 categories per asset");
  for (const auto& value : values) {
    if (!valid_name(value) || value.size() > 256 || value.front() == '/' || value.back() == '/' ||
        value.find("//") != std::string::npos)
      throw std::invalid_argument("Use category names separated by /, without empty levels (up to 256 bytes)");
    std::istringstream path(value);
    for (std::string level; std::getline(path, level, '/');)
      if (!valid_name(level)) throw std::invalid_argument("Category levels must have a name");
  }
}

LibraryAsset read_asset(const std::filesystem::path& directory) {
  const auto io = io_path(directory);
  std::ifstream input(io / "asset.info", std::ios::binary);
  std::string signature, name, file, resources;
  if (!(input >> signature >> std::quoted(name) >> std::quoted(file) >> std::quoted(resources)) ||
      signature != "VECTO-ASSET-1" || !valid_name(name) || path_of(file).filename() != path_of(file) ||
      !AssetLibrary::supports(path_of(file)))
    throw std::runtime_error("Invalid library entry: " + utf8(directory));
  LibraryAsset asset{utf8(directory.filename()), std::move(name), directory / path_of(file), path_of(resources)};
  asset.tagging = read_tagging(directory);
  std::ifstream variant(io / "variant.info", std::ios::binary);
  if (variant && (!(variant >> std::quoted(asset.variant) >> std::quoted(asset.variant_group)) ||
      !valid_name(asset.variant) || !valid_name(asset.variant_group)))
    throw std::runtime_error("Invalid icon variant metadata");
  if (const auto watched = read_watch(directory)) {
    asset.folder_id = watched->folder;
    asset.file = asset.resource_directory / path_of(file);
    asset.available = watched->available;
  }
  if (asset.id.starts_with("pack-")) {
    const auto separator = asset.id.find("--", 5);
    if (separator == std::string::npos) throw std::runtime_error("Invalid pack asset identity");
    asset.pack_id = asset.id.substr(5, separator - 5);
  }
  const auto details = io / "organization.info";
  if (std::filesystem::exists(details)) {
    std::ifstream metadata(details, std::ios::binary);
    std::size_t count{};
    auto& organization = asset.organization;
    if (!(metadata >> signature >> std::quoted(organization.collection) >> organization.favorite >> count) ||
        signature != "VECTO-ASSET-ORGANIZATION-1" || count > 64)
      throw std::runtime_error("Invalid asset organization: " + utf8(directory));
    for (std::size_t i = 0; i < count; ++i) {
      std::string tag;
      if (!(metadata >> std::quoted(tag))) throw std::runtime_error("Invalid asset tags");
      organization.tags.push_back(std::move(tag));
    }
    validate(organization);
  }
  std::ifstream categories(io / "categories.info", std::ios::binary);
  if (categories) {
    std::size_t count{};
    if (!(categories >> signature >> count) || signature != "VECTO-ASSET-CATEGORIES-1" || count > 64)
      throw std::runtime_error("Invalid asset categories: " + utf8(directory));
    for (std::size_t i = 0; i < count; ++i) {
      std::string category;
      if (!(categories >> std::quoted(category))) throw std::runtime_error("Incomplete asset categories");
      asset.categories.push_back(std::move(category));
    }
    validate_categories(asset.categories);
  }
  asset.attribution = read_attribution(directory);
  return asset;
}

void replace_file(const std::filesystem::path& source, const std::filesystem::path& destination) {
#ifdef _WIN32
  if (!MoveFileExW(io_path(source).c_str(), io_path(destination).c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    throw std::runtime_error("Could not publish library file");
#else
  std::filesystem::rename(source, destination);
#endif
}

void write_metadata(const std::filesystem::path& directory, const char* filename, const std::string& text) {
  const auto temporary = io_path(directory) / (core::make_uuid_v7().text() + ".tmp");
  try {
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    output << text;
    output.close();
    if (!output) throw std::runtime_error("Could not write asset metadata");
    const auto destination = directory / filename;
    replace_file(temporary, destination);
  } catch (...) {
    std::error_code ignored;
    std::filesystem::remove(temporary, ignored);
    throw;
  }
}

void write_asset(const std::filesystem::path& directory, const LibraryAsset& asset) {
  std::ostringstream text;
  text << "VECTO-ASSET-1\n" << std::quoted(asset.name) << '\n'
       << std::quoted(utf8(asset.file.filename())) << '\n'
       << std::quoted(utf8(asset.resource_directory)) << '\n';
  write_metadata(directory, "asset.info", text.str());
}

void copy_source(const std::filesystem::path& original, const std::filesystem::path& destination, std::stop_token stop,
                 std::uintmax_t limit = max_source_bytes) {
  // Sources can sit in deep document resource folders (past MAX_PATH on Windows).
  const auto source = io_path(original);
  const auto size = std::filesystem::file_size(source);
  const auto modified = std::filesystem::last_write_time(source);
  if (!size || size > limit) throw std::runtime_error("Asset source is empty or exceeds the import size limit");
  std::ifstream input(source, std::ios::binary);
  std::ofstream output(destination, std::ios::binary);
  std::array<char, 64 * 1024> buffer{};
  for (std::uintmax_t copied = 0; copied < size;) {
    if (stop.stop_requested()) throw std::runtime_error("Asset import cancelled");
    const auto count = static_cast<std::streamsize>(std::min<std::uintmax_t>(buffer.size(), size - copied));
    input.read(buffer.data(), count);
    output.write(buffer.data(), count);
    if (!input || !output) throw std::runtime_error("Could not copy asset source: " + utf8(original));
    copied += static_cast<std::uintmax_t>(count);
  }
  output.close();
  if (!output || std::filesystem::file_size(source) != size || std::filesystem::last_write_time(source) != modified)
    throw std::runtime_error("Asset source changed while importing; retry");
}

core::Document package_images(const core::Document& source, const std::filesystem::path& directory,
    std::stop_token stop, bool embedded_only = false) {
  auto portable = source;
  for (const auto& image : source.raster.images()) {
    if (image.video || (embedded_only && !image.locator.empty())) continue;
    if (stop.stop_requested()) throw std::runtime_error("Template save cancelled");
    const auto original = core::reference_file_path(image.locator);
    const auto resource = directory / "resources" / (image.id.text() + extension(original));
    std::filesystem::create_directories(resource.parent_path());
    if (image.original && !image.original->bytes.empty()) {
      const auto& bytes = image.original->bytes;
      if (bytes.size() > max_source_bytes) throw std::runtime_error("Template image exceeds the import size limit");
      std::ofstream output(resource, std::ios::binary);
      for (std::size_t offset = 0; offset < bytes.size();) {
        if (stop.stop_requested()) throw std::runtime_error("Template save cancelled");
        const auto count = std::min<std::size_t>(64 * 1024, bytes.size() - offset);
        output.write(reinterpret_cast<const char*>(bytes.data() + offset), static_cast<std::streamsize>(count));
        if (!output) throw std::runtime_error("Could not write template image");
        offset += count;
      }
      output.close();
      if (!output) throw std::runtime_error("Could not finish template image");
    } else {
      if (!original.is_absolute()) throw std::runtime_error("Load the missing image before saving a template: " + image.name);
      copy_source(original, resource, stop);
    }
    auto copy = image;
    copy.locator = core::reference_utf8_path(std::filesystem::absolute(resource));
    copy.relative_path = true;
    if (!portable.raster.replace_image(image.id, std::move(copy))) throw std::runtime_error("Could not package template image");
  }
  return portable;
}
}  // namespace asset_library_detail
using namespace asset_library_detail;

bool LibraryAsset::is_template() const { return extension(file) == ".vecto"; }

void validate_asset_metadata(const AssetOrganization& organization, const std::vector<std::string>& categories) {
  validate(organization);
  validate_categories(categories);
}

AssetLibrary::AssetLibrary(std::filesystem::path directory) : directory_(std::move(directory)) {
  if (directory_.empty()) throw std::invalid_argument("Asset library needs a directory");
}

bool AssetLibrary::supports(const std::filesystem::path& file) {
  const auto suffix = extension(file);
  return suffix == ".svg" || suffix == ".svgz" || suffix == ".png" || suffix == ".jpg" ||
      suffix == ".jpeg" || suffix == ".exr" || suffix == ".tga" || suffix == ".dds" || suffix == ".tif" ||
      suffix == ".tiff" || suffix == ".vecto";
}

std::filesystem::path AssetLibrary::asset_directory(const std::string& id) const {
  if (id.starts_with("pack-") && std::ranges::all_of(id, [](unsigned char c) {
      return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; })) {
    const auto separator = id.find("--", 5);
    if (separator != std::string::npos) {
      const auto pack_id = id.substr(5, separator - 5);
      for (const auto& pack : packs())
        if (pack.release.id == pack_id) return pack.directory / id;
    }
    throw std::invalid_argument("Icon pack is not installed");
  }
  if (id.empty() || std::ranges::any_of(id, [](unsigned char c) { return !std::isxdigit(c) && c != '-'; }))
    throw std::invalid_argument("Invalid asset identity");
  return directory_ / id;
}

std::vector<LibraryAsset> AssetLibrary::assets() const {
  std::vector<LibraryAsset> result;
  if (!std::filesystem::exists(directory_)) return result;
  for (const auto& entry : std::filesystem::directory_iterator(directory_)) {
    if (!entry.is_directory() || entry.path().filename().native().starts_with('.')) continue;
    const auto id = utf8(entry.path().filename());
    if (std::ranges::any_of(id, [](unsigned char c) { return !std::isxdigit(c) && c != '-'; })) continue;
    if (const auto watched = read_watch(entry.path()); watched && !watched->present) continue;
    result.push_back(read_asset(entry.path()));
  }
  for (const auto& pack : packs()) {
    for (const auto& entry : std::filesystem::directory_iterator(pack.directory)) {
      if (entry.is_directory() && utf8(entry.path().filename()).starts_with("pack-"))
        result.push_back(read_asset(entry.path()));
    }
  }
  std::ranges::sort(result, [](const auto& a, const auto& b) {
    return a.name == b.name ? a.id < b.id : a.name < b.name;
  });
  return result;
}

LibraryAsset AssetLibrary::import_file(const std::filesystem::path& source, std::stop_token stop) const {
  if (!supports(source)) throw std::invalid_argument("Choose a Vecto, SVG, PNG, JPEG, EXR, TGA or DDS file");
  const auto absolute = std::filesystem::absolute(source).lexically_normal();
  const auto size = std::filesystem::file_size(absolute);
  const auto suffix = extension(source);
  const auto limit = (suffix == ".svg" || suffix == ".svgz") ? 64ULL * 1024 * 1024 : max_source_bytes;
  if (!size || size > limit) throw std::runtime_error("Asset is empty or exceeds the import size limit");
  if (suffix == ".vecto") {
    if (stop.stop_requested()) throw std::runtime_error("Asset import cancelled");
    core::Document document(false);
    const auto result = core::DocumentCodec::read(absolute, document);
    if (!result.ok) throw std::runtime_error(result.message);
    const auto name = utf8(source.stem());
    return save_template(document, valid_name(name) ? name : "Document template", stop);
  }
  std::filesystem::create_directories(directory_);
  const auto id = core::make_uuid_v7().text();
  const auto staging = directory_ / ("." + id + ".import");
  if (!std::filesystem::create_directory(staging)) throw std::runtime_error("Could not stage library asset");
  LibraryAsset asset{id, utf8(source.stem()), asset_directory(id) / ("source" + suffix), absolute.parent_path()};
  if (!valid_name(asset.name)) asset.name = "Asset";
  try {
    copy_source(absolute, staging / asset.file.filename(), stop, limit);
    write_asset(staging, asset);
    if (stop.stop_requested()) throw std::runtime_error("Asset import cancelled");
    std::filesystem::rename(staging, asset_directory(id));
    return asset;
  } catch (...) {
    std::error_code ignored;
    std::filesystem::remove_all(staging, ignored);
    throw;
  }
}

LibraryAsset AssetLibrary::save_template(const core::Document& document, const std::string& name,
                                          std::stop_token stop) const {
  if (!valid_name(name)) throw std::invalid_argument("Template names must contain 1–512 bytes of printable text");
  if (stop.stop_requested()) throw std::runtime_error("Template save cancelled");
  std::filesystem::create_directories(directory_);
  const auto id = core::make_uuid_v7().text();
  const auto staging = directory_ / ("." + id + ".import");
  if (!std::filesystem::create_directory(staging)) throw std::runtime_error("Could not stage document template");
  LibraryAsset asset{id, name, asset_directory(id) / "source.vecto", asset_directory(id)};
  try {
    const auto portable = package_images(document, staging, stop);
    const auto result = core::DocumentCodec::write_atomic(staging / "source.vecto", portable);
    if (!result.ok) throw std::runtime_error(result.message);
    write_asset(staging, asset);
    if (stop.stop_requested()) throw std::runtime_error("Template save cancelled");
    std::filesystem::rename(staging, asset_directory(id));
    return asset;
  } catch (...) {
    std::error_code ignored;
    std::filesystem::remove_all(staging, ignored);
    throw;
  }
}

PreparedLibraryAsset AssetLibrary::prepare_selection(NativeAsset captured, const std::string& name,
    const AssetOrganization& organization, const std::vector<std::string>& categories,
    const NativeAssetPrepare& prepare, std::stop_token stop) const {
  if (!valid_name(name)) throw std::invalid_argument("Asset names must contain 1–512 bytes of printable text");
  validate_asset_metadata(organization, categories);
  const auto saved_categories = native_asset_categories(captured, categories);
  validate_asset_metadata(organization, saved_categories);
  if (!prepare || stop.stop_requested()) throw std::runtime_error("Native asset capture cancelled");
  auto board = captured.document.artboard(); board.name = name;
  if (!captured.document.replace_artboard(board)) throw std::runtime_error("Invalid native asset artboard");
  std::filesystem::create_directories(directory_);
  const auto id = core::make_uuid_v7().text();
  const auto staging = directory_ / ("." + id + ".native");
  if (!std::filesystem::create_directory(staging)) throw std::runtime_error("Could not stage native asset");
  LibraryAsset asset{id, name, asset_directory(id) / "source.vecto", asset_directory(id)};
  asset.organization = organization; asset.categories = saved_categories;
  try {
    captured.document = package_images(captured.document, staging, stop, true);
    const auto preview = prepare(captured, staging, stop);
    if (preview.size() < 8 || preview.size() > (16U << 20) ||
        std::string_view(reinterpret_cast<const char*>(preview.data()), 8) != std::string_view("\x89PNG\r\n\x1a\n", 8))
      throw std::runtime_error("Native asset preview is unavailable");
    const auto saved = core::DocumentCodec::write_atomic(staging / "source.vecto", captured.document);
    if (!saved.ok) throw std::runtime_error(saved.message);
    write_native_asset_info(staging, captured.info);
    write_asset(staging, asset);
    std::ostringstream organization_text, category_text;
    organization_text << "VECTO-ASSET-ORGANIZATION-1\n" << std::quoted(organization.collection) << '\n'
        << organization.favorite << '\n' << organization.tags.size() << '\n';
    for (const auto& tag : organization.tags) organization_text << std::quoted(tag) << '\n';
    category_text << "VECTO-ASSET-CATEGORIES-1\n" << saved_categories.size() << '\n';
    for (const auto& category : saved_categories) category_text << std::quoted(category) << '\n';
    write_metadata(staging, "organization.info", organization_text.str());
    write_metadata(staging, "categories.info", category_text.str());
    write_metadata(staging, "revision.info", core::make_uuid_v7().text() + '\n');
    std::ofstream image(staging / "preview.png", std::ios::binary);
    image.write(reinterpret_cast<const char*>(preview.data()), static_cast<std::streamsize>(preview.size()));
    image.close(); if (!image) throw std::runtime_error("Could not save native preview");
    if (stop.stop_requested()) throw std::runtime_error("Native asset capture cancelled");
    return {asset, std::make_shared<const core::AssetLibraryEdit>(staging, asset_directory(id))};
  } catch (...) {
    std::error_code ignored; std::filesystem::remove_all(staging, ignored); throw;
  }
}

void AssetLibrary::replace_selection(const std::filesystem::path& contents, NativeAsset captured, const std::string& name,
    const NativeAssetPrepare& prepare, std::stop_token stop) {
  if (!valid_name(name)) throw std::invalid_argument("Asset names must contain 1–512 bytes of printable text");
  if (!std::filesystem::is_regular_file(contents / "selection.info") || !std::filesystem::is_regular_file(contents / "source.vecto"))
    throw std::runtime_error("Only saved selections can be edited");
  if (!prepare || stop.stop_requested()) throw std::runtime_error("Native asset capture cancelled");
  const auto existing = read_asset(contents);
  const auto categories = native_asset_categories(captured, existing.categories);
  validate_asset_metadata(existing.organization, categories);
  auto board = captured.document.artboard(); board.name = name;
  if (!captured.document.replace_artboard(board)) throw std::runtime_error("Invalid native asset artboard");
  const auto parent = contents.parent_path();
  const auto staging = parent / ("." + core::make_uuid_v7().text() + ".native");
  const auto backup = parent / ("." + core::make_uuid_v7().text() + ".native");
  if (!std::filesystem::create_directory(staging)) throw std::runtime_error("Could not stage native asset");
  try {
    constexpr std::array replaced{"source.vecto", "selection.info", "preview.png", "revision.info"};
    for (const auto& entry : std::filesystem::directory_iterator(contents)) {
      if (std::ranges::find(replaced, entry.path().filename().string()) != replaced.end()) continue;
      std::filesystem::copy(entry.path(), staging / entry.path().filename(), std::filesystem::copy_options::recursive);
    }
    captured.document = package_images(captured.document, staging, stop, true);
    const auto preview = prepare(captured, staging, stop);
    if (preview.size() < 8 || preview.size() > (16U << 20) ||
        std::string_view(reinterpret_cast<const char*>(preview.data()), 8) != std::string_view("\x89PNG\r\n\x1a\n", 8))
      throw std::runtime_error("Native asset preview is unavailable");
    const auto saved = core::DocumentCodec::write_atomic(staging / "source.vecto", captured.document);
    if (!saved.ok) throw std::runtime_error(saved.message);
    write_native_asset_info(staging, captured.info);
    std::ostringstream category_text;
    category_text << "VECTO-ASSET-CATEGORIES-1\n" << categories.size() << '\n';
    for (const auto& category : categories) category_text << std::quoted(category) << '\n';
    write_metadata(staging, "categories.info", category_text.str());
    write_metadata(staging, "revision.info", core::make_uuid_v7().text() + '\n');
    std::ofstream image(staging / "preview.png", std::ios::binary);
    image.write(reinterpret_cast<const char*>(preview.data()), static_cast<std::streamsize>(preview.size()));
    image.close(); if (!image) throw std::runtime_error("Could not save native preview");
    if (stop.stop_requested()) throw std::runtime_error("Native asset capture cancelled");
    std::filesystem::rename(contents, backup);
    std::error_code moved; std::filesystem::rename(staging, contents, moved);
    if (moved) { std::filesystem::rename(backup, contents); throw std::runtime_error("Could not update the library asset"); }
  } catch (...) {
    std::error_code ignored; std::filesystem::remove_all(staging, ignored); throw;
  }
  std::error_code ignored; std::filesystem::remove_all(backup, ignored);
}

void AssetLibrary::organize(const std::string& id, const AssetOrganization& organization) const {
  validate(organization);
  const auto directory = asset_directory(id);
  (void)read_asset(directory);
  std::ostringstream text;
  text << "VECTO-ASSET-ORGANIZATION-1\n" << std::quoted(organization.collection) << '\n'
       << organization.favorite << '\n' << organization.tags.size() << '\n';
  for (const auto& tag : organization.tags) text << std::quoted(tag) << '\n';
  write_metadata(directory, "organization.info", text.str());
  if (std::filesystem::exists(directory / "revision.info"))
    write_metadata(directory, "revision.info", core::make_uuid_v7().text() + '\n');
}

void AssetLibrary::rename(const std::string& id, const std::string& name) const {
  if (!valid_name(name)) throw std::invalid_argument("Asset names must contain 1–512 bytes of printable text");
  const auto directory = asset_directory(id);
  auto asset = read_asset(directory);
  asset.name = name;
  write_asset(directory, asset);
  if (std::filesystem::exists(directory / "revision.info"))
    write_metadata(directory, "revision.info", core::make_uuid_v7().text() + '\n');
}

void AssetLibrary::categorize(const std::string& id, const std::vector<std::string>& categories) const {
  validate_categories(categories);
  const auto directory = asset_directory(id);
  (void)read_asset(directory);
  std::ostringstream text;
  text << "VECTO-ASSET-CATEGORIES-1\n" << categories.size() << '\n';
  for (const auto& category : categories) text << std::quoted(category) << '\n';
  write_metadata(directory, "categories.info", text.str());
  if (std::filesystem::exists(directory / "revision.info"))
    write_metadata(directory, "revision.info", core::make_uuid_v7().text() + '\n');
}

void AssetLibrary::remove(const std::string& id) const {
  if (id.starts_with("pack-")) throw std::invalid_argument("Use Manage Libraries to remove an icon pack");
  const auto directory = asset_directory(id);
  if (!read_asset(directory).folder_id.empty())
    throw std::invalid_argument("Use Remove Library to unregister a watched folder; source files are kept");
  std::filesystem::remove_all(directory);
}

}  // namespace vecto::application
