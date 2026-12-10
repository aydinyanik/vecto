#include "asset_library_internal.hpp"
#include "vecto/core/document_value_types.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace vecto::application {
namespace asset_library_detail {
std::optional<WatchedAsset> read_watch(const std::filesystem::path& directory) {
  const auto file = io_path(directory) / "watch.info";
  if (!std::filesystem::exists(file)) return {};
  std::ifstream input(file, std::ios::binary);
  std::string signature;
  WatchedAsset watch;
  if (!(input >> signature >> std::quoted(watch.folder) >> std::quoted(watch.identity) >> watch.size >>
      watch.modified >> watch.available >> watch.present) || signature != "VECTO-ASSET-WATCH-1")
    throw std::runtime_error("Invalid watched asset: " + utf8(directory));
  return watch;
}

void write_watch(const std::filesystem::path& directory, const WatchedAsset& watch) {
  std::ostringstream text;
  text << "VECTO-ASSET-WATCH-1\n" << std::quoted(watch.folder) << '\n' << std::quoted(watch.identity) << '\n'
       << watch.size << ' ' << watch.modified << ' ' << watch.available << ' ' << watch.present << '\n';
  write_metadata(directory, "watch.info", text.str());
}
}  // namespace asset_library_detail

namespace {
using namespace asset_library_detail;

bool within(const std::filesystem::path& path, const std::filesystem::path& parent) {
  const auto relative = path.lexically_relative(parent);
  return !relative.empty() && *relative.begin() != "..";
}

std::filesystem::path folder_directory(const std::filesystem::path& catalog, const std::string& id) {
  if (id.empty() || std::ranges::any_of(id, [](unsigned char c) { return !std::isxdigit(c) && c != '-'; }))
    throw std::invalid_argument("Invalid folder identity");
  return catalog / ".folders" / id;
}

AssetFolder read_folder(const std::filesystem::path& directory) {
  std::ifstream input(directory / "folder.info", std::ios::binary);
  std::string signature, path;
  AssetFolder folder;
  if (!(input >> signature >> std::quoted(path) >> folder.paused) || signature != "VECTO-ASSET-FOLDER-1")
    throw std::runtime_error("Invalid watched folder");
  folder.id = utf8(directory.filename());
  folder.path = path_of(path);
  std::error_code error;
  folder.available = std::filesystem::is_directory(folder.path, error);
  return folder;
}

void write_folder(const std::filesystem::path& directory, const AssetFolder& folder) {
  std::ostringstream text;
  text << "VECTO-ASSET-FOLDER-1\n" << std::quoted(utf8(folder.path)) << '\n' << folder.paused << '\n';
  write_metadata(directory, "folder.info", text.str());
}

// A volume/file identity survives renames without hashing or loading media. Only
// unique matches with unchanged size/time are reused; ambiguous hard links aren't.
std::string file_identity(const std::filesystem::path& file) {
#ifdef _WIN32
  const auto handle = CreateFileW(file.c_str(), FILE_READ_ATTRIBUTES,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return {};
  BY_HANDLE_FILE_INFORMATION info{};
  const bool ok = GetFileInformationByHandle(handle, &info) != 0;
  CloseHandle(handle);
  if (!ok) return {};
  return std::to_string(info.dwVolumeSerialNumber) + ":" + std::to_string(info.nFileIndexHigh) + ":" +
      std::to_string(info.nFileIndexLow) + ":" + std::to_string(info.ftCreationTime.dwHighDateTime) + ":" +
      std::to_string(info.ftCreationTime.dwLowDateTime);
#else
  struct stat info{};
  if (stat(file.c_str(), &info) != 0) return {};
  return std::to_string(info.st_dev) + ":" + std::to_string(info.st_ino);
#endif
}

void check_cancelled(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Folder indexing cancelled");
}
}  // namespace

std::vector<AssetFolder> AssetLibrary::folders() const {
  std::vector<AssetFolder> result;
  if (!std::filesystem::exists(directory_ / ".folders")) return result;
  for (const auto& entry : std::filesystem::directory_iterator(directory_ / ".folders"))
    if (entry.is_directory() && !entry.path().filename().native().starts_with('.')) result.push_back(read_folder(entry.path()));
  std::ranges::sort(result, {}, &AssetFolder::path);
  return result;
}

AssetFolder AssetLibrary::add_folder(const std::filesystem::path& path) const {
  const auto absolute = std::filesystem::canonical(path);
  if (!std::filesystem::is_directory(absolute)) throw std::invalid_argument("Choose a folder to watch");
  for (const auto& component : absolute) if (component == ".vecto-icon-packs")
    throw std::invalid_argument("Downloaded pack storage cannot be watched as a source folder");
  const auto catalog = std::filesystem::weakly_canonical(std::filesystem::absolute(directory_));
  if (within(absolute, catalog)) throw std::invalid_argument("The asset catalog cannot watch its own storage");
  for (const auto& folder : folders()) {
    if (folder.path == absolute) return folder;
    if (within(absolute, folder.path) || within(folder.path, absolute))
      throw std::invalid_argument("This folder overlaps an existing watched library");
  }
  AssetFolder folder{core::make_uuid_v7().text(), absolute};
  const auto destination = folder_directory(directory_, folder.id);
  const auto staging = destination.parent_path() / ("." + folder.id);
  std::filesystem::create_directories(staging);
  try {
    write_folder(staging, folder);
    std::filesystem::rename(staging, destination);
  } catch (...) {
    std::filesystem::remove_all(staging);
    throw;
  }
  return folder;
}

void AssetLibrary::pause_folder(const std::string& id, bool paused) const {
  const auto directory = folder_directory(directory_, id);
  auto folder = read_folder(directory);
  folder.paused = paused;
  write_folder(directory, folder);
}

void AssetLibrary::remove_folder(const std::string& id) const {
  const auto directory = folder_directory(directory_, id);
  (void)read_folder(directory);
  for (const auto& entry : std::filesystem::directory_iterator(directory_)) {
    if (!entry.is_directory() || entry.path().filename().native().starts_with('.')) continue;
    if (const auto watched = read_watch(entry.path()); watched && watched->folder == id)
      std::filesystem::remove_all(entry.path());  // Catalog metadata only, never the watched path.
  }
  std::filesystem::remove_all(directory);
}

std::vector<std::filesystem::path> AssetLibrary::rescan_folder(const std::string& id, std::stop_token stop,
    std::function<void(const LibraryAsset&)> updated) const {
  const auto folder = read_folder(folder_directory(directory_, id));
  struct Record { LibraryAsset asset; WatchedAsset watch; };
  std::vector<Record> previous;
  std::map<std::filesystem::path, std::size_t> by_path;
  std::map<std::string, std::vector<std::size_t>> by_identity;
  for (const auto& entry : std::filesystem::directory_iterator(directory_)) {
    check_cancelled(stop);
    if (!entry.is_directory() || entry.path().filename().native().starts_with('.')) continue;
    const auto watch = read_watch(entry.path());
    if (!watch || watch->folder != id) continue;
    auto asset = read_asset(entry.path());
    by_path[asset.file] = previous.size();
    if (!watch->identity.empty()) by_identity[watch->identity].push_back(previous.size());
    previous.push_back({std::move(asset), *watch});
  }
  std::vector<std::filesystem::path> paths{folder.path.parent_path()};
  if (!folder.available) {
    for (auto& record : previous) if (record.watch.available) {
      check_cancelled(stop);
      record.watch.available = false;
      write_watch(asset_directory(record.asset.id), record.watch);
      record.asset.available = false;
      if (updated && record.watch.present) updated(record.asset);
    }
    return paths;
  }
  paths.push_back(folder.path);
  const auto catalog = std::filesystem::weakly_canonical(std::filesystem::absolute(directory_));
  struct Source { std::filesystem::path path; WatchedAsset watch; };
  std::vector<Source> sources;
  std::map<std::string, std::size_t> counts;
  const auto publish_new = [&](const Source& source) {
    const auto asset_id = core::make_uuid_v7().text();
    const auto staging = directory_ / ("." + asset_id + ".watch");
    LibraryAsset asset{asset_id, utf8(source.path.stem()), source.path, source.path.parent_path(), {}, id};
    const bool native = asset.is_native_selection();
    if (native) {
      const auto metadata = read_asset(source.path.parent_path());
      asset.name = metadata.name; asset.organization = metadata.organization; asset.categories = metadata.categories;
      asset.tagging = metadata.tagging;
    }
    if (!valid_name(asset.name)) asset.name = "Asset";
    std::filesystem::create_directory(staging);
    try {
      write_asset(staging, asset);
      if (native) for (const auto* name : {"organization.info", "categories.info", "tagging.info"}) {
        const auto from = source.path.parent_path() / name;
        if (std::filesystem::is_regular_file(from)) std::filesystem::copy_file(from, staging / name);
      }
      write_watch(staging, source.watch);
      check_cancelled(stop);
      std::filesystem::rename(staging, asset_directory(asset_id));
    } catch (...) {
      std::filesystem::remove_all(staging);
      throw;
    }
    if (updated) updated(asset);
  };
  for (auto it = std::filesystem::recursive_directory_iterator(folder.path); it != std::filesystem::recursive_directory_iterator(); ++it) {
    check_cancelled(stop);
    const auto name = utf8(it->path().filename());
    const auto staging_suffix = name.ends_with(".native") ? 7U : name.ends_with(".library") ? 8U : 0U;
    if (it->is_directory() && name.starts_with('.') && staging_suffix &&
        core::is_uuid_v7(std::string_view(name).substr(1, name.size() - staging_suffix - 1))) {
      it.disable_recursion_pending(); continue;
    }
    if (it->is_symlink() || within(it->path(), catalog) || it->path().filename() == ".vecto-icon-packs") {
      it.disable_recursion_pending(); continue;
    }
    auto file = it->path();
    if (it->is_directory()) {
      paths.push_back(file);
      if (!std::filesystem::is_regular_file(file / "selection.info")) continue;
      it.disable_recursion_pending(); file /= "source.vecto";
    }
    if (!std::filesystem::is_regular_file(file) || !supports(file)) continue;
    paths.push_back(file);
    Source source{file, {id, file_identity(file), std::filesystem::file_size(file),
        static_cast<std::int64_t>(std::filesystem::last_write_time(file).time_since_epoch().count())}};
    if (previous.empty()) publish_new(source);  // First indexing is visible incrementally.
    else {
      if (!source.watch.identity.empty()) ++counts[source.watch.identity];
      sources.push_back(std::move(source));
    }
  }
  if (previous.empty()) return paths;
  std::set<std::filesystem::path> current_paths;
  for (const auto& source : sources) current_paths.insert(source.path);
  std::set<std::size_t> retained;
  for (const auto& source : sources) {
    check_cancelled(stop);
    auto found = by_path.find(source.path);
    std::optional<std::size_t> match;
    if (found != by_path.end()) match = found->second;
    else if (!source.watch.identity.empty() && counts[source.watch.identity] == 1) {
      const auto candidates = by_identity.find(source.watch.identity);
      if (candidates != by_identity.end() && candidates->second.size() == 1) {
        const auto index = candidates->second.front();
        const auto& old = previous[index];
        if (!current_paths.contains(old.asset.file) && old.watch.size == source.watch.size &&
            old.watch.modified == source.watch.modified) match = index;
      }
    }
    if (!match) { publish_new(source); continue; }
    retained.insert(*match);
    auto& old = previous[*match];
    const auto destination = asset_directory(old.asset.id);
    const bool renamed = old.asset.file != source.path;
    if (renamed) {
      if (old.asset.name == utf8(old.asset.file.stem())) old.asset.name = utf8(source.path.stem());
      old.asset.file = source.path;
      old.asset.resource_directory = source.path.parent_path();
      write_asset(destination, old.asset);
    }
    if (old.watch != source.watch || renamed) {
      write_watch(destination, source.watch);
      old.asset.available = true;
      if (updated) updated(old.asset);
    }
  }
  for (std::size_t i = 0; i < previous.size(); ++i) if (!retained.contains(i) && previous[i].watch.present) {
    check_cancelled(stop);
    previous[i].watch.present = false;
    write_watch(asset_directory(previous[i].asset.id), previous[i].watch);
  }
  return paths;
}
}  // namespace vecto::application
