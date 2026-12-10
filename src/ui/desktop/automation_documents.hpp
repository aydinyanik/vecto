#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <cstdint>
#include <vector>

namespace vecto::core { struct EditorServices; enum class ProjectStorage; }
namespace vecto_desktop {
struct BackupScope;  // document_backup_service.hpp
// The production desktop file handlers (File > Save, New, Open and Close Project) and project
// tab switching, without their prompts or modal error dialogs. VectoWindow implements it for
// API lifecycle calls.
class DocumentFiles {
 public:
  struct Project final {
    std::uint64_t id{};
    QString path;  // empty while unsaved
    QString name;
    bool dirty{};
  };
  // Every open project in tab order, and the active one's ID.
  [[nodiscard]] virtual std::vector<Project> open_projects() const = 0;
  [[nodiscard]] virtual std::uint64_t active_project() const = 0;
  // File › Restore from Backup's search folders and its test for the backups of the open
  // project `project` (an ID from open_projects()).
  [[nodiscard]] virtual BackupScope backup_scope(std::uint64_t project) const = 0;
  // Each returns an empty string on success, otherwise the reason it was refused.
  // Save and Save As write `storage` (preserve keeps an existing folder project's form).
  virtual QString save_to(const QString& file, vecto::core::ProjectStorage storage) = 0;
  // Opens into a new active project tab; an untouched Untitled active tab is retired. A
  // template (a backup) opens as a new unsaved project and never writes to `file`.
  virtual QString open_project(const QString& file, bool as_template) = 0;
  virtual QString new_project() = 0;  // adds a new Untitled active tab
  virtual QString activate_project(std::uint64_t id) = 0;
  virtual QString close_project(std::uint64_t id) = 0;  // discards that project's unsaved edits

 protected:
  ~DocumentFiles() = default;
};

namespace automation {
[[nodiscard]] bool lifecycle_method(const QString& method);
// Side-effect free: the active document's path, dirty state and state token, and every open tab.
[[nodiscard]] QJsonObject document_status(vecto::core::EditorServices&, const DocumentFiles&);
// Side-effect free: the backups File › Restore from Backup lists, newest first, each marked
// `current` when it belongs to the requested (default: active) project.
[[nodiscard]] QJsonObject document_backups(const QJsonObject& params, const DocumentFiles&);
// Runs one lifecycle mutation on the editor thread; throws Error for refusals with no side effect.
[[nodiscard]] QJsonObject document_lifecycle(const QString& method, const QJsonObject& params,
                                             vecto::core::EditorServices&, DocumentFiles&);
}  // namespace automation
}  // namespace vecto_desktop
