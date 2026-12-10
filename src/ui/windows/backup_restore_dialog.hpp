#pragma once
#include "vecto/application/document_backups.hpp"
#include <QString>
#include <filesystem>
#include <functional>
#include <vector>
class QWidget;
namespace vecto::ui::windows {
// File › Restore from Backup: backups in `folders`, newest first. `current`
// marks the active document's backups, which are listed alone by default.
// Returns the chosen backup file, or an empty string.
QString choose_backup(QWidget* parent, const std::vector<std::filesystem::path>& folders,
                      const std::function<bool(const application::BackupEntry&)>& current);
} // namespace vecto::ui::windows
