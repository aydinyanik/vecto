#pragma once

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include "vecto/application/document_backups.hpp"
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

class QWidget;
namespace vecto::core { class EditorCore; }
namespace vecto_desktop {
class ProjectController;

// Folders File › Restore from Backup searches: the backup folder and the Backups
// folders beside the open and recently opened documents.
std::vector<std::filesystem::path> backup_search_folders(const QStringList& open_documents = {});
// What File › Restore from Backup lists: the search folders for the open projects, and
// whether a backup belongs to the open project at `project` (an index; the dialog uses
// the active one, whose backups it lists alone by default).
struct BackupScope final {
  std::vector<std::filesystem::path> folders;
  std::function<bool(const vecto::application::BackupEntry&)> current;
};
BackupScope backup_scope(const ProjectController& projects, int project);

// Auto-save: every open project that changed is written to a backup file once per
// interval, encoded and written on a worker thread. Adds File › Restore from Backup.
// Automated (smoke) sessions write no backups.
class DocumentBackupService final : public QObject {
 public:
  DocumentBackupService(QWidget& window, vecto::core::EditorCore& editor, ProjectController& projects,
                        std::function<void(const QString&)> open_backup,
                        std::function<void(const QString&)> warn, std::function<bool()> automated);
  ~DocumentBackupService() override;

 private:
  void tick();
  void restore();
  struct State;
  std::unique_ptr<State> state_;
};
}  // namespace vecto_desktop
