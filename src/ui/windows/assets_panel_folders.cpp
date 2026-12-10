#include "assets_panel.hpp"
#include "assets_panel_facets.hpp"
#include "file_browser_dialog.hpp"
#include "product_dialog.hpp"
#include "ui_icons.hpp"

#include <QtCore/QFileInfo>
#include <QtCore/QFileSystemWatcher>
#include <QtCore/QSettings>
#include <QtCore/QSet>
#include <QtCore/QSignalBlocker>
#include <QtCore/QRegularExpression>
#include <QtCore/QSortFilterProxyModel>
#include <QtCore/QStandardPaths>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
std::filesystem::path path_of(const QString& text) { return std::filesystem::path(text.toStdU16String()); }
QString text_of(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }
}  // namespace

void AssetsPanel::initialize_folders(QVBoxLayout* layout) {
  auto* row = new QHBoxLayout;
  row->setSpacing(4);
  source_ = new AssetFacetButton("Libraries", this);
  source_->setObjectName("AssetLibrarySource");
  source_->setAccessibleName("Asset library");
  source_->set_options({{"", "Imported assets"}});
  source_->set_values(QSettings().value("assets/sources").toStringList());
  row->addWidget(source_, 1);
  add_folder_ = new QToolButton(this);
  add_folder_->setObjectName("AssetLibraryAddFolder");
  set_icon_button(add_folder_, u"folder-plus", "Add Folder · Watch files in place", {18, 18});
  add_folder_->setAutoRaise(true);
  row->addWidget(add_folder_);
  folder_options_ = new QToolButton(this);
  folder_options_->setObjectName("AssetLibraryFolderOptions");
  set_icon_button(folder_options_, u"ellipsis", "Library options · Import / Export", {18, 18});
  folder_options_->setAutoRaise(true);
  row->addWidget(folder_options_);
  manage_packs_ = new QToolButton(this);
  manage_packs_->setObjectName("AssetLibraryManagePacks");
  set_icon_button(manage_packs_, u"download", "Manage Libraries · Download icon packs", {18, 18});
  manage_packs_->setAutoRaise(true);
  row->addWidget(manage_packs_);
  layout->addLayout(row);
  source_->changed = [this] {
    QSettings().setValue("assets/sources", source_->values());
    update_filters();
  };
  connect(add_folder_, &QToolButton::clicked, this, [this] {
    const auto path = run_file_browser(this, {.mode = FileBrowserMode::folder, .title = "Add Watched Folder"});
    if (!path.isEmpty()) add_folder(path);
  });
  connect(folder_options_, &QToolButton::clicked, this, [this] { folder_menu(); });
  connect(manage_packs_, &QToolButton::clicked, this, [this] { manage_packs(); });
  watcher_ = new QFileSystemWatcher(this);
  connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& path) {
    if (path == text_of(library_.directory())) refresh();
    else queue_folder_scan();
  });
  connect(watcher_, &QFileSystemWatcher::fileChanged, this, [this] { queue_folder_scan(); });
  folder_debounce_.setSingleShot(true);
  folder_debounce_.setInterval(350);
  connect(&folder_debounce_, &QTimer::timeout, this, [this] {
    if (!work_.valid()) { scan_queued_ = false; scan_folders(); }
  });
  // Bounded native watches plus reconciliation cover notification limits, missed
  // network-filesystem events, and removable drives whose parent disappeared too.
  folder_poll_.setInterval(30000);
  connect(&folder_poll_, &QTimer::timeout, this, [this] { if (!folders_.empty()) queue_folder_scan(); });
  folder_poll_.start();
}

void AssetsPanel::queue_folder_scan() {
  scan_queued_ = true;
  folder_debounce_.start();
}

void AssetsPanel::add_folder(const QString& path) {
  if (path.isEmpty() || work_.valid()) return;
  source_->set_values({});
  scan_folders({}, false, path);
}

void AssetsPanel::scan_folders(const QString& id, bool explicit_rescan, const QString& add_path) {
  if (work_.valid()) { queue_folder_scan(); return; }
  indexing_ = true;
  folder_progress_ = std::make_shared<FolderProgress>();
  if (!add_path.isEmpty()) report_status("Indexing watched folder…");
  else if (explicit_rescan) report_status("Rescanning watched libraries…");
  start([progress = folder_progress_, id, explicit_rescan, add_path](const auto& library, std::stop_token stop) {
    QString added;
    if (!add_path.isEmpty()) added = QString::fromStdString(library.add_folder(path_of(add_path)).id);
    const auto update = [progress](const application::LibraryAsset& asset) {
      const std::lock_guard lock(progress->mutex);
      // Intermediate display updates are bounded; the final snapshot is complete.
      if (progress->pending.size() < 256) progress->pending.push_back(asset);
    };
    QStringList errors;
    for (const auto& folder : library.folders()) {
      if (stop.stop_requested()) break;
      const auto folder_id = QString::fromStdString(folder.id);
      const bool requested = explicit_rescan && (id == "*" || id == folder_id);
      if (folder.paused && folder.available && !requested && added != folder_id) continue;
      try {
        const auto paths = library.rescan_folder(folder.id, stop, update);
        progress->paths.insert(progress->paths.end(), paths.begin(), paths.end());
      } catch (const std::exception& error) {
        errors.push_back(text_of(folder.path.filename()) + ": " + QString::fromUtf8(error.what()));
        progress->paths.push_back(folder.path);
        progress->paths.push_back(folder.path.parent_path());
      }
    }
    if (stop.stop_requested()) return QString("Folder indexing cancelled · Rescan to continue");
    if (!errors.isEmpty()) return errors.join('\n');
    if (!added.isEmpty()) return QString("Watching folder · Source files stay in place");
    return explicit_rescan ? QString("Asset library refreshed") : QString{};
  });
}

void AssetsPanel::refresh_sources() {
  QList<AssetFacetButton::Option> choices{{"", "Imported assets"}};
  for (const auto& folder : folders_) {
    auto label = text_of(folder.path.filename());
    if (label.isEmpty()) label = text_of(folder.path);
    if (!folder.available) label += " · Unavailable";
    else if (folder.paused) label += " · Paused";
    choices.push_back({QString::fromStdString(folder.id), label, text_of(folder.path)});
  }
  for (const auto& pack : packs_) {
    choices.push_back({QString::fromStdString("pack:" + pack.release.id), QString::fromStdString(pack.release.name),
        QString::fromStdString(pack.release.version + " · " + pack.release.license_id)});
  }
  auto values = source_->values();
  values.removeIf([&](const auto& value) {
    return std::ranges::none_of(choices, [&](const auto& option) { return option.value == value; });
  });
  source_->set_options(std::move(choices));
  source_->set_values(std::move(values));
}

void AssetsPanel::update_watches(const std::vector<std::filesystem::path>& paths) {
  QSet<QString> desired;
  if (QFileInfo::exists(text_of(library_.directory()))) desired.insert(text_of(library_.directory()));
  constexpr qsizetype max_watches = 2048;
  for (const auto& path : paths) {
    if (desired.size() == max_watches) break;
    const auto text = text_of(path);
    if (QFileInfo::exists(text)) desired.insert(text);
  }
  auto watched = watcher_->directories();
  watched.append(watcher_->files());
  QStringList remove;
  for (const auto& path : watched) {
    if (desired.contains(path)) desired.remove(path);
    else remove.push_back(path);
  }
  if (!remove.isEmpty()) watcher_->removePaths(remove);
  if (!desired.isEmpty()) watcher_->addPaths(desired.values());
}

void AssetsPanel::create_library() {
  const auto entered = prompt_text(this, "New Library", "Library name", "My Library", "Create");
  if (!entered) return;
  const auto name = entered->trimmed();
  const auto report = [this](const QString& message) { if (status_message_) status_message_(message); };
  if (name.isEmpty() || name.size() > 128 || name.startsWith('.') || name.contains(QRegularExpression(R"([/\\:*?"<>|])")))
    return report("Name the library without path characters");
  const auto root = path_of(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)) / "asset-libraries";
  const auto directory = root / path_of(name);
  std::error_code error;
  if (std::filesystem::exists(directory, error)) return report("A library named " + name + " already exists");
  if (!std::filesystem::create_directories(directory, error)) return report("Cannot create the library folder");
  add_folder(text_of(directory));
}

std::vector<std::pair<QString, std::filesystem::path>> AssetsPanel::writable_libraries() const {
  std::vector<std::pair<QString, std::filesystem::path>> result{{"Main Library", library_.directory()}};
  for (const auto& folder : folders_)
    if (!folder.paused && folder.available) result.emplace_back(text_of(folder.path.filename()), folder.path);
  return result;
}

void AssetsPanel::folder_menu() {
  QMenu menu(this);
  menu.addAction("AI Model Settings…", this, &AssetsPanel::manage_tagging)->setObjectName("AssetLibraryAITags");
  menu.addSeparator();
  if (exchange_active_) {
    menu.addAction("Cancel Library Exchange", this, [this] { stop_.request_stop(); });
  } else if (indexing_) {
    menu.addAction("Cancel Indexing", this, [this] { stop_.request_stop(); scan_queued_ = false; folder_debounce_.stop(); });
  } else if (!work_.valid()) {
    menu.addAction("New Library…", this, [this] { create_library(); })->setObjectName("AssetLibraryNewLibrary");
    menu.addAction("Import Library Pack…", this, [this] { request_library_import(); })->setObjectName("AssetLibraryImportPack");
    auto* selected = menu.addAction("Export Selected Assets…", this, [this] { request_library_export(true); });
    selected->setObjectName("AssetLibraryExportSelected"); selected->setEnabled(!selected_assets().empty());
    auto* results = menu.addAction("Export Filtered Results…", this, [this] { request_library_export(false); });
    results->setObjectName("AssetLibraryExportResults"); results->setEnabled(filter_->rowCount() > 0);
    menu.addSeparator();
    const auto sources = source_->values();
    const auto id = sources.size() == 1 ? sources.front() : QString{};
    menu.addAction("Rescan", this, [this, id] { scan_folders(id, true); });
    for (const auto& folder : folders_) {
      if (!sources.isEmpty() && !sources.contains(QString::fromStdString(folder.id))) continue;
      auto* actions = sources.size() == 1 ? &menu : menu.addMenu(text_of(folder.path.filename()));
      auto* pause = actions->addAction(folder.paused ? "Resume Watching" : "Pause Watching", this, [this, folder] {
        start([folder](const auto& library, std::stop_token) {
          library.pause_folder(folder.id, !folder.paused);
          return QString{};
        });
        queue_folder_scan();
      });
      pause->setObjectName("AssetLibraryPauseFolder");
      actions->addAction("Reveal Folder", this, [folder] { QDesktopServices::openUrl(QUrl::fromLocalFile(text_of(folder.path))); });
      actions->addSeparator();
      auto* remove = actions->addAction("Remove Library · Keep Source Files", this, [this, folder] {
        start([folder](const auto& library, std::stop_token) {
          library.remove_folder(folder.id);
          return QString("Watched library removed · Source files kept");
        });
        queue_folder_scan();
      });
      remove->setObjectName("AssetLibraryRemoveFolder");
    }
  }
  if (!menu.isEmpty()) menu.exec(folder_options_->mapToGlobal(QPoint(0, folder_options_->height())));
}
}  // namespace vecto::ui::windows
