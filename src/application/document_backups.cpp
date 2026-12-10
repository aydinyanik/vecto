#include "vecto/application/document_backups.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_codec.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <system_error>

namespace vecto::application {
namespace {
constexpr std::string_view marker = " (backup ";
constexpr std::string_view extension = ".vecto";
constexpr std::size_t stamp_size = 19;  // YYYY-MM-DD HH-MM-SS

std::filesystem::path utf8_path(std::string_view text) {
  return std::filesystem::path(std::u8string(text.begin(), text.end()));
}
std::string utf8(const std::filesystem::path& path) {
  const auto text = path.u8string();
  return {text.begin(), text.end()};
}
// File-system safe on every platform; the folder already scopes the document.
std::string safe_name(std::string_view name) {
  std::string result;
  for (const char c : name)
    result += static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos
        ? '_' : c;
  while (!result.empty() && (result.back() == ' ' || result.back() == '.')) result.pop_back();
  return result.empty() ? std::string("Untitled") : result;
}
std::uint32_t fnv1a(std::string_view text) {
  std::uint32_t hash = 2166136261u;
  for (const char c : text) hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
  return hash;
}
std::tm local_time(std::chrono::system_clock::time_point time) {
  const auto value = std::chrono::system_clock::to_time_t(time);
  std::tm result{};
#ifdef _WIN32
  localtime_s(&result, &value);
#else
  localtime_r(&value, &result);
#endif
  return result;
}
// Splits "<name> (backup <stamp>).vecto"; false for any other file.
bool parse(const std::filesystem::path& file, BackupEntry& entry) {
  const auto name = utf8(file.filename());
  const auto suffix_size = marker.size() + stamp_size + 1 + extension.size();
  if (name.size() <= suffix_size || !name.ends_with(extension) ||
      name.compare(name.size() - suffix_size, marker.size(), marker) != 0 ||
      name[name.size() - extension.size() - 1] != ')')
    return false;
  std::tm parts{};
  const auto stamp = name.substr(name.size() - extension.size() - 1 - stamp_size, stamp_size);
#if defined(_WIN32)
  // MSVC deprecates sscanf; sscanf_s reads %d fields identically.
  const int fields = sscanf_s(stamp.c_str(), "%4d-%2d-%2d %2d-%2d-%2d", &parts.tm_year, &parts.tm_mon,
                              &parts.tm_mday, &parts.tm_hour, &parts.tm_min, &parts.tm_sec);
#else
  const int fields = std::sscanf(stamp.c_str(), "%4d-%2d-%2d %2d-%2d-%2d", &parts.tm_year, &parts.tm_mon,
                                 &parts.tm_mday, &parts.tm_hour, &parts.tm_min, &parts.tm_sec);
#endif
  if (fields != 6) return false;
  parts.tm_year -= 1900;
  parts.tm_mon -= 1;
  parts.tm_isdst = -1;
  const auto seconds = std::mktime(&parts);
  if (seconds == static_cast<std::time_t>(-1)) return false;
  entry.path = file;
  entry.document = name.substr(0, name.size() - suffix_size);
  entry.time = std::chrono::system_clock::from_time_t(seconds);
  std::error_code error;
  entry.size = std::filesystem::file_size(file, error);
  if (error) entry.size = 0;
  return true;
}
void collect(const std::filesystem::path& folder, std::vector<BackupEntry>& entries) {
  std::error_code error;
  for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
    BackupEntry entry;
    if (it->is_regular_file(error) && parse(it->path(), entry)) entries.push_back(std::move(entry));
  }
}
void newest_first(std::vector<BackupEntry>& entries) {
  std::ranges::sort(entries, [](const BackupEntry& a, const BackupEntry& b) {
    return a.time != b.time ? a.time > b.time : a.path > b.path;
  });
}
}  // namespace

std::string backup_name(std::string_view name) { return safe_name(name); }

std::filesystem::path backup_directory(const BackupSettings& settings, const std::filesystem::path& document) {
  if (document.empty()) return settings.user_folder / utf8_path(unsaved_backup_folder);
  if (settings.location == BackupLocation::document_folder)
    return document.parent_path() / utf8_path(document_backup_folder);
  const auto absolute = utf8(document.lexically_normal());
  char hash[9];
  std::snprintf(hash, sizeof hash, "%08x", static_cast<unsigned>(fnv1a(absolute)));
  return settings.user_folder / utf8_path(safe_name(utf8(document.stem())) + "-" + hash);
}

std::filesystem::path backup_file(const std::filesystem::path& directory, std::string_view name,
                                  std::chrono::system_clock::time_point time) {
  const auto parts = local_time(time);
  char stamp[stamp_size + 1];
  std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H-%M-%S", &parts);
  return directory / utf8_path(safe_name(name) + std::string(marker) + stamp + ")" + std::string(extension));
}

core::ActionResult write_backup(const std::filesystem::path& directory, std::string_view name,
                                const core::Document& document, const core::DocumentViewSettings& view,
                                std::chrono::system_clock::time_point time, const BackupRetention& keep) {
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) return {false, utf8(directory) + ": cannot create backup folder: " + error.message()};
  const auto file = backup_file(directory, name, time);
  auto result = core::DocumentCodec::write_atomic(file, document, view);
  if (!result.ok) return result;
  std::vector<BackupEntry> entries;
  collect(directory, entries);
  newest_first(entries);
  const auto stem = safe_name(name);
  const bool unsaved = directory.filename() == utf8_path(unsaved_backup_folder);
  const auto lifetime = std::max<std::chrono::system_clock::duration>(
      unsaved_backup_lifetime, std::chrono::days{keep.daily + 1});
  // Newest first, so the first backup seen in an hour or day is that bucket's last one.
  int recent = 0;
  std::vector<std::int64_t> hours, days;
  for (const auto& entry : entries) {
    if (entry.document != stem) {
      if (unsaved && time - entry.time > lifetime) std::filesystem::remove(entry.path, error);
      continue;
    }
    const auto parts = local_time(entry.time);
    const std::int64_t day = (parts.tm_year + 1900) * 1000LL + parts.tm_yday;
    const std::int64_t hour = day * 100 + parts.tm_hour;
    bool kept = recent++ < std::max(keep.recent, 1);
    if (std::ranges::find(hours, hour) == hours.end() && static_cast<int>(hours.size()) < keep.hourly) {
      hours.push_back(hour);
      kept = true;
    }
    if (std::ranges::find(days, day) == days.end() && static_cast<int>(days.size()) < keep.daily) {
      days.push_back(day);
      kept = true;
    }
    if (!kept) std::filesystem::remove(entry.path, error);
  }
  return result;
}

std::vector<BackupEntry> list_backups(std::span<const std::filesystem::path> folders) {
  std::vector<BackupEntry> entries;
  std::vector<std::filesystem::path> seen;
  const auto visit = [&](const std::filesystem::path& folder) {
    std::error_code error;
    auto canonical = std::filesystem::weakly_canonical(folder, error);
    if (error) canonical = folder.lexically_normal();
    if (std::ranges::find(seen, canonical) != seen.end()) return;
    seen.push_back(canonical);
    collect(folder, entries);
  };
  for (const auto& folder : folders) {
    if (folder.empty()) continue;
    visit(folder);
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
      if (it->is_directory(error)) visit(it->path());
  }
  newest_first(entries);
  return entries;
}

}  // namespace vecto::application
