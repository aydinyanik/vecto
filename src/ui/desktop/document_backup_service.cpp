#include "document_backup_service.hpp"
#include "project_controller.hpp"
#include "vecto/application/document_backups.hpp"
#include "vecto/core/document_session.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "../tablet_input.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "../windows/backup_restore_dialog.hpp"
#include "../windows/backup_settings_page.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QFileInfo>
#include <QtCore/QPointer>
#include <QtCore/QSettings>
#include <QtCore/QThreadPool>
#include <QtCore/QTimer>
#include <QtGui/QAction>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidget>
#include <algorithm>
#include <chrono>
#include <unordered_map>

namespace vecto_desktop {
namespace {
using Clock = std::chrono::steady_clock;
// Due backups wait at most this long; a busy gesture defers them to the next check.
constexpr auto check_interval = std::chrono::seconds{30};

std::filesystem::path path(const QString& text) {
  const auto utf8 = text.toUtf8();
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}
std::string name(const ProjectController::Project& project) {
  const auto text = project.path.isEmpty()
      ? project.name + QStringLiteral(" (started ") +
            project.started.toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")) + QLatin1Char(')')
      : QFileInfo(project.path).completeBaseName();
  return text.toStdString();
}
}  // namespace

struct DocumentBackupService::State {
  struct Tracked {
    vecto::core::Document written{false};  // the last document written to a backup
    vecto::core::Document pending{false};
    bool has_written{};
    bool writing{};
    Clock::time_point last;
  };
  QWidget& window;
  vecto::core::EditorCore& editor;
  ProjectController& projects;
  std::function<void(const QString&)> open_backup;
  std::function<void(const QString&)> warn;
  std::function<bool()> automated;
  QTimer timer;
  State(QWidget& w, vecto::core::EditorCore& e, ProjectController& p, std::function<void(const QString&)> open,
        std::function<void(const QString&)> warning, std::function<bool()> is_automated)
      : window(w), editor(e), projects(p), open_backup(std::move(open)), warn(std::move(warning)),
        automated(std::move(is_automated)) {}
  std::unordered_map<std::uint64_t, Tracked> tracked;
  QString last_error;
};

DocumentBackupService::DocumentBackupService(QWidget& window, vecto::core::EditorCore& editor,
    ProjectController& projects, std::function<void(const QString&)> open_backup,
    std::function<void(const QString&)> warn, std::function<bool()> automated)
    : QObject(&window), state_(std::make_unique<State>(window, editor, projects, std::move(open_backup),
                                                       std::move(warn), std::move(automated))) {
  connect(&state_->timer, &QTimer::timeout, this, [this] { tick(); });
  state_->timer.start(check_interval);
  if (auto* file = window.findChild<QMenu*>(QStringLiteral("FileMenu"))) {
    auto* action = new QAction(QStringLiteral("Restore from Backup…"), this);
    action->setObjectName(QStringLiteral("RestoreBackupMenuAction"));
    action->setToolTip(vecto::ui::windows::attribute_tooltip(action->objectName()));
    connect(action, &QAction::triggered, this, [this] { restore(); });
    // Directly after Save As, with the other document file commands.
    const auto actions = file->actions();
    QAction* before = nullptr;
    for (qsizetype i = 0; i + 1 < actions.size(); ++i)
      if (actions[i]->objectName() == QStringLiteral("SaveAsDocumentMenuAction")) before = actions[i + 1];
    file->insertAction(before, action);
  }
}

DocumentBackupService::~DocumentBackupService() = default;

void DocumentBackupService::tick() {
  auto& s = *state_;
  const auto settings = vecto::ui::windows::load_backup_settings();
  if (!settings.enabled || (s.automated && s.automated())) return;
  const auto& session = s.editor.session;
  // Never in the middle of a gesture or text edit; the next check catches up.
  if (session.transaction_active() || session.text_edit() || vecto::ui::TabletInput::buttons() != Qt::NoButton)
    return;
  const auto now = Clock::now();
  const auto projects = s.projects.projects();
  std::erase_if(s.tracked, [&](const auto& entry) {
    return !entry.second.writing && std::ranges::none_of(projects, [&](const auto& p) { return p.id == entry.first; });
  });
  for (int index = 0; index < static_cast<int>(projects.size()); ++index) {
    const auto& project = projects[index];
    auto [it, inserted] = s.tracked.try_emplace(project.id);
    auto& tracked = it->second;
    if (inserted) tracked.last = now;
    if (tracked.writing || now - tracked.last < std::chrono::minutes{settings.interval_minutes}) continue;
    const auto& document = project.session->document;
    // Unchanged since the last backup, or identical to the saved or opened file.
    if (document == project.session->saved_document || (tracked.has_written && document == tracked.written))
      continue;
    tracked.writing = true;
    tracked.last = now;
    tracked.pending = document;
    auto copy = index == s.projects.active() ? s.editor.document_for_save() : document;
    const auto directory = vecto::application::backup_directory(settings, path(project.path));
    QThreadPool::globalInstance()->start(
        [guard = QPointer<DocumentBackupService>(this), id = project.id, directory, file = name(project),
         copy = std::move(copy), view = project.session->view_settings, keep = settings.keep]() mutable {
          auto result = vecto::application::write_backup(directory, file, copy, view,
                                                         std::chrono::system_clock::now(), keep);
          copy = vecto::core::Document(false);  // release the snapshot off the UI thread
          QMetaObject::invokeMethod(QCoreApplication::instance(), [guard, id, result = std::move(result)] {
            if (!guard) return;
            auto& state = *guard->state_;
            const auto found = state.tracked.find(id);
            if (found == state.tracked.end()) return;
            auto& tracked = found->second;
            tracked.writing = false;
            if (result.ok) {
              tracked.written = std::move(tracked.pending);
              tracked.has_written = true;
              state.last_error.clear();
            } else {
              tracked.pending = vecto::core::Document(false);
              const auto message = QStringLiteral("Auto-save backup failed: ") + QString::fromStdString(result.message);
              if (message != state.last_error && state.warn) state.warn(message);
              state.last_error = message;
            }
          }, Qt::QueuedConnection);
        });
  }
}

std::vector<std::filesystem::path> backup_search_folders(const QStringList& open_documents) {
  const auto settings = vecto::ui::windows::load_backup_settings();
  auto document_settings = settings;
  document_settings.location = vecto::application::BackupLocation::document_folder;
  std::vector<std::filesystem::path> folders{settings.user_folder};
  // Recent documents cover Backups folders of files that are no longer open, e.g. after a crash.
  for (const auto& document : open_documents + QSettings().value(QStringLiteral("files/recentDocuments")).toStringList())
    if (!document.isEmpty())
      folders.push_back(vecto::application::backup_directory(document_settings, path(document)));
  return folders;
}

BackupScope backup_scope(const ProjectController& controller, int project) {
  const auto settings = vecto::ui::windows::load_backup_settings();
  auto document_settings = settings;
  document_settings.location = vecto::application::BackupLocation::document_folder;
  const auto projects = controller.projects();
  QStringList open_documents;
  for (const auto& open : projects) open_documents.push_back(open.path);
  const auto& target = projects.at(static_cast<std::size_t>(project));
  auto user_settings = settings;
  user_settings.location = vecto::application::BackupLocation::user_folder;
  const auto target_path = path(target.path);
  std::vector directories{vecto::application::backup_directory(user_settings, target_path),
                          vecto::application::backup_directory(document_settings, target_path)};
  return {backup_search_folders(open_documents),
          [directories = std::move(directories), target_name = vecto::application::backup_name(name(target))](
              const vecto::application::BackupEntry& entry) {
            return entry.document == target_name &&
                std::ranges::find(directories, entry.path.parent_path()) != directories.end();
          }};
}

void DocumentBackupService::restore() {
  auto& s = *state_;
  const auto scope = backup_scope(s.projects, s.projects.active());
  const auto file = vecto::ui::windows::choose_backup(&s.window, scope.folders, scope.current);
  if (!file.isEmpty() && s.open_backup) s.open_backup(file);
}
}  // namespace vecto_desktop
