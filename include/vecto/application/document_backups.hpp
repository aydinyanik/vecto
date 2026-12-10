#pragma once
// Auto-save backups: timestamped copies of open documents, written beside the
// document or into a user folder, never over the document's own file.
#include "vecto/core/action_result.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct DocumentViewSettings;
}

namespace vecto::application {

enum class BackupLocation : std::uint8_t { user_folder, document_folder };

// Per document: the newest `recent` backups, plus the last backup of each of the
// latest `hourly` clock hours and `daily` days that have backups. Hours and days
// without changes have none, so breaks do not use up the hourly or daily slots.
struct BackupRetention final {
  int recent{12};
  int hourly{24};
  int daily{7};
};

struct BackupSettings final {
  bool enabled{true};
  int interval_minutes{5};
  BackupRetention keep;
  BackupLocation location{BackupLocation::user_folder};
  std::filesystem::path user_folder;  // must be set; the UI supplies the platform default
};

struct BackupEntry final {
  std::filesystem::path path;
  std::string document;  // the name the backup was written under
  std::chrono::system_clock::time_point time;
  std::uintmax_t size{};
};

// Folder name used for unsaved documents inside the user folder.
inline constexpr std::string_view unsaved_backup_folder = "Unsaved";
// Subfolder created next to a saved document for Document Folder backups.
inline constexpr std::string_view document_backup_folder = "Backups";
// Unsaved backups older than this, or than the daily retention, are removed when
// that folder is next written.
inline constexpr auto unsaved_backup_lifetime = std::chrono::days{30};

// The file-system safe form of a document name that backups are stored and listed under.
[[nodiscard]] std::string backup_name(std::string_view name);
// Where backups of `document` go; an empty path is an unsaved document, which
// always uses the user folder. User-folder backups of saved documents get one
// folder per document path, so equal names in different folders stay apart.
[[nodiscard]] std::filesystem::path backup_directory(const BackupSettings& settings,
                                                     const std::filesystem::path& document);
// "<name> (backup YYYY-MM-DD HH-MM-SS).vecto" in local time.
[[nodiscard]] std::filesystem::path backup_file(const std::filesystem::path& directory, std::string_view name,
                                                std::chrono::system_clock::time_point time);
// Writes one backup atomically, then deletes the backups of `name` that `keep`
// no longer retains. Safe on a worker thread with a document copy.
core::ActionResult write_backup(const std::filesystem::path& directory, std::string_view name,
                                const core::Document& document, const core::DocumentViewSettings& view,
                                std::chrono::system_clock::time_point time, const BackupRetention& keep);
// Backups directly inside each folder and its immediate subfolders, newest first.
[[nodiscard]] std::vector<BackupEntry> list_backups(std::span<const std::filesystem::path> folders);

}  // namespace vecto::application
