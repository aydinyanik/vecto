#include "automation_documents.hpp"
#include "automation_protocol.hpp"
#include "document_backup_service.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QTimeZone>
#include <chrono>
#include <cmath>
#include <algorithm>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int path_limit = static_cast<int>(kDocumentPathBytes);
constexpr std::size_t kBackupListing = 1024;  // backups per document_backups reply

DocumentFiles::Project active(const DocumentFiles& files) {
  const auto projects = files.open_projects();
  const auto found = std::ranges::find(projects, files.active_project(), &DocumentFiles::Project::id);
  if (found == projects.end()) throw Error("internal_error", "The active project is not listed");
  return *found;
}
QString canonical(const QString& path) {
  const QFileInfo info(path);
  return info.canonicalFilePath().isEmpty() ? info.absoluteFilePath() : info.canonicalFilePath();
}
void check(const std::optional<LifecycleRefusal>& refusal) {
  if (refusal) throw Error(text(refusal->code), refusal->message.c_str());
}
std::filesystem::path native(const QString& path) { return std::filesystem::path(path.toStdU16String()); }
UnsavedChoice unsaved(const QJsonObject& params) {
  if (!params.contains("unsaved")) return UnsavedChoice::refuse;
  const auto choice = string(params, "unsaved", 16);
  if (choice == "refuse") return UnsavedChoice::refuse;
  if (choice == "save") return UnsavedChoice::save;
  if (choice == "discard") return UnsavedChoice::discard;
  throw Error("invalid_request", "unsaved must be refuse, save or discard");
}
std::uint64_t project_id(const QJsonObject& params) {
  const auto id = number(params, "project");
  if (id < 1 || id > 9007199254740991.0 || std::floor(id) != id)
    throw Error("invalid_request", "project must be a positive integer project ID");
  return static_cast<std::uint64_t>(id);
}
bool flag(const QJsonObject& params, const QString& key) {
  if (!params.contains(key)) return false;
  if (!params.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean flag");
  return params.value(key).toBool();
}
// Save As › Single file (a STORE ZIP .vecto) or Project folder (a new .vectoproject folder);
// omitted keeps the existing behaviour (preserve: new paths are single files).
ProjectStorage storage(const QJsonObject& params) {
  if (!params.contains("storage")) return ProjectStorage::preserve;
  const auto choice = string(params, "storage", 16);
  if (choice == "single_file") return ProjectStorage::single_file;
  if (choice == "folder") return ProjectStorage::folder;
  throw Error("invalid_request", "storage must be single_file or folder");
}
QJsonValue stored(const QString& path) {
  if (path.isEmpty()) return QJsonValue::Null;
  const auto form = DocumentCodec::stored_storage(native(path));
  return !form ? QJsonValue(QJsonValue::Null) : *form == ProjectStorage::folder ? "folder" : "single_file";
}
std::uint64_t listed_project(const QJsonObject& params, const DocumentFiles& files) {
  if (!params.contains("project")) return files.active_project();
  const auto id = project_id(params);
  const auto projects = files.open_projects();
  if (std::ranges::find(projects, id, &DocumentFiles::Project::id) == projects.end())
    throw Error("not_found", "No open project tab has that ID");
  return id;
}
QString display(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }
}  // namespace

bool lifecycle_method(const QString& method) {
  return method == "document_new" || method == "document_open" || method == "document_save" ||
      method == "document_save_as" || method == "document_activate" || method == "document_close" ||
      method == "document_restore_backup";
}

QJsonObject document_backups(const QJsonObject& params, const DocumentFiles& files) {
  const auto project = listed_project(params, files);
  const bool current_only = flag(params, "current_only");
  auto limit = kBackupListing;
  if (params.contains("limit")) {
    const auto value = number(params, "limit");
    if (value < 1 || value > static_cast<double>(kBackupListing) || std::floor(value) != value)
      throw Error("out_of_range", "limit must be an integer from 1 to 1024");
    limit = static_cast<std::size_t>(value);
  }
  const auto scope = files.backup_scope(project);
  QJsonArray folders, backups;
  for (const auto& folder : scope.folders)  // open and recent documents can share a Backups folder
    if (!folders.contains(display(folder))) folders.append(display(folder));
  std::size_t total{};
  for (const auto& entry : vecto::application::list_backups(scope.folders)) {
    const bool current = scope.current(entry);
    if (current_only && !current) continue;
    if (total++ >= limit) continue;
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(entry.time.time_since_epoch()).count();
    backups.append(QJsonObject{{"path", display(entry.path)}, {"document", text(entry.document)},
        {"time", QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::UTC).toString(Qt::ISODate)},
        {"size", static_cast<double>(entry.size)}, {"current", current}});
  }
  return {{"project", static_cast<double>(project)}, {"folders", folders}, {"backups", backups},
          {"total", static_cast<double>(total)}, {"truncated", total > limit}};
}

QJsonObject document_status(EditorServices& editor, const DocumentFiles& files) {
  auto result = document(editor);
  const auto project = active(files);
  result["path"] = project.path.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(canonical(project.path));
  result["name"] = project.name;
  result["storage"] = stored(project.path);
  QJsonArray projects;
  for (const auto& tab : files.open_projects())
    projects.append(QJsonObject{{"id", static_cast<double>(tab.id)},
        {"path", tab.path.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(canonical(tab.path))},
        {"name", tab.name}, {"dirty", tab.dirty}, {"active", tab.id == project.id}, {"storage", stored(tab.path)}});
  result["project"] = static_cast<double>(project.id);
  result["projects"] = projects;
  return result;
}

QJsonObject document_lifecycle(const QString& method, const QJsonObject& params, EditorServices& editor,
                               DocumentFiles& files) {
  // Every refusal below precedes the first side effect, so it changes nothing.
  const auto expected = state(object(params, "expected"), editor.automation.state());
  check(editor.automation.lifecycle_precondition(expected));
  const auto previous = active(files);
  const auto previous_document = text(editor.automation.state().document.text());
  const bool dirty = editor.session.dirty();
  QJsonValue written = QJsonValue::Null;
  auto form = ProjectStorage::preserve;
  const auto save = [&](const QString& file) {
    if (const auto error = files.save_to(file, form); !error.isEmpty()) throw Error("save_failed", error.toUtf8().constData());
    written = QJsonObject{{"written", true}, {"path", canonical(file)}, {"storage", stored(file)}};
  };
  // New/Open/Restore add a tab and Activate switches tabs; only Close discards a project.
  const auto switches = method == "document_new" || method == "document_open" || method == "document_activate" ||
      method == "document_restore_backup";
  const auto closes = method == "document_close";
  QString file;
  std::uint64_t target{};
  UnsavedChoice choice{UnsavedChoice::refuse};
  if (method == "document_save") {
    if (previous.path.isEmpty()) throw Error("path_required", "The untitled document needs Save As");
    file = previous.path;
  } else if (method == "document_save_as") {
    file = string(params, "path", path_limit);
    form = storage(params);
    const bool folder = form == ProjectStorage::folder;
    check(AutomationCommands::validate_document_path(native(file),
        folder ? DocumentPathUse::save_as_folder : DocumentPathUse::save_as, flag(params, "overwrite")));
    // As the desktop: the new folder holds Project.vecto (and Paint/) and is created by the write.
    if (folder) file = QDir(file).filePath(QStringLiteral("Project.vecto"));
  } else if (method == "document_restore_backup") {
    // Only a backup File › Restore from Backup lists for the open projects; it opens as a
    // new unsaved project and never writes to the backup or the document it came from.
    file = string(params, "path", path_limit);
    const auto requested = native(file);
    const auto listed = vecto::application::list_backups(files.backup_scope(previous.id).folders);
    if (!requested.is_absolute() || std::ranges::none_of(listed, [&](const auto& entry) {
          std::error_code error;
          return std::filesystem::equivalent(entry.path, requested, error);
        }))
      throw Error("not_found", "Not a backup that Restore from Backup lists; use document_backups paths");
  } else if (method == "document_open") {
    file = string(params, "path", path_limit);
    check(AutomationCommands::validate_document_path(native(file), DocumentPathUse::open, false));
    const auto projects = files.open_projects();
    if (std::ranges::any_of(projects, [&](const auto& p) { return !p.path.isEmpty() && canonical(p.path) == canonical(file); }))
      throw Error("already_open", "That file is already open in a project tab");
  } else if (method == "document_activate") {
    target = project_id(params);
    const auto projects = files.open_projects();
    if (std::ranges::find(projects, target, &DocumentFiles::Project::id) == projects.end())
      throw Error("not_found", "No open project tab has that ID");
  } else if (closes) {
    choice = unsaved(params);
    check(AutomationCommands::unsaved_precondition(dirty, !previous.path.isEmpty(), choice));
  }
  if (!switches && !closes) save(file);  // A refused write throws before any state was adopted.
  else if (closes && dirty && choice == UnsavedChoice::save) save(previous.path);

  // After a file write, a later failure is reported with the write rather than thrown.
  const auto partial = [&](const QString& code, const QString& message) {
    return QJsonObject{{"error", QJsonObject{{"code", code}, {"message", message}}}, {"file", written},
        {"document", document_status(editor, files)}, {"state", state(editor.automation.state())}};
  };
  if (method == "document_open" || method == "document_restore_backup") {
    if (const auto error = files.open_project(file, method == "document_restore_backup"); !error.isEmpty())
      return partial("open_failed", error);
  } else if (method == "document_new") {
    if (const auto error = files.new_project(); !error.isEmpty()) return partial("operation_failed", error);
  } else if (method == "document_activate") {
    if (const auto error = files.activate_project(target); !error.isEmpty()) return partial("operation_failed", error);
  } else if (closes) {
    if (const auto error = files.close_project(previous.id); !error.isEmpty()) return partial("close_failed", error);
  }
  QJsonObject result{{"status", "committed"}, {"committed", true}, {"operation", method.mid(9)}, {"file", written},
      {"document", document_status(editor, files)}, {"state", state(editor.automation.state())}};
  if (method == "document_restore_backup") result["restored"] = display(native(file));
  if (switches || closes) {
    // Open retires an untouched Untitled previous tab, as the desktop does.
    const auto projects = files.open_projects();
    QJsonObject before{{"project", static_cast<double>(previous.id)}, {"document", previous_document},
        {"path", previous.path.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(canonical(previous.path))},
        {"closed", std::ranges::find(projects, previous.id, &DocumentFiles::Project::id) == projects.end()}};
    if (closes) before["unsaved"] = !dirty ? "clean" : choice == UnsavedChoice::save ? "saved" : "discarded";
    result["previous"] = before;
  }
  return result;
}
}  // namespace vecto_desktop::automation
