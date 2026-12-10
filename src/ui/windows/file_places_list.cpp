#include "file_places_list.hpp"

#include "file_browser_support.hpp"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QSettings>
#include <QtCore/QSignalBlocker>
#include <QtCore/QStandardPaths>
#include <QtGui/QKeySequence>
#include <QtGui/QShortcut>
#include <QtWidgets/QMenu>
#include "product_dialog.hpp"

#include <algorithm>
#include <vector>

namespace vecto::ui::windows {
namespace {

using namespace file_browser;

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kKindRole = Qt::UserRole + 2;

QStringList bookmarks() { return QSettings().value(kBookmarksKey).toStringList(); }

}  // namespace

FilePlacesList::FilePlacesList(QWidget* parent) : QListWidget(parent) {
  setObjectName(QStringLiteral("FileBrowserPlaces"));
  setAccessibleName(QStringLiteral("Locations, bookmarks and recent folders"));
  setStyleSheet(QStringLiteral(
      "QListWidget#FileBrowserPlaces{background:#191A18;border:0;border-radius:6px;outline:0;padding:6px 4px;}"
      "QListWidget#FileBrowserPlaces::item{padding:4px 6px;border:0;border-radius:4px;color:#C8CAC4;}"
      "QListWidget#FileBrowserPlaces::item:hover{background:#262724;}"
      "QListWidget#FileBrowserPlaces::item:selected{background:#493729;color:#EEEEEE;}"
      "QListWidget#FileBrowserPlaces::item:disabled{color:#7E817A;background:transparent;}"));
  setIconSize({16, 16});
  setContextMenuPolicy(Qt::CustomContextMenu);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setTextElideMode(Qt::ElideMiddle);
  connect(this, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { open_place(item); });
  connect(this, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) { open_place(item); });
  connect(this, &QListWidget::customContextMenuRequested, this, [this](QPoint at) { show_menu(at); });
  auto* remove = new QShortcut(QKeySequence(QKeySequence::Delete), this);
  remove->setContext(Qt::WidgetWithChildrenShortcut);
  connect(remove, &QShortcut::activated, this, [this] { remove_place(currentItem()); });
}

void FilePlacesList::set_document_folder(const QString& folder) {
  if (same_path(folder, document_folder_)) return;
  document_folder_ = folder;
  rebuild();
}

void FilePlacesList::set_current_folder(const QString& folder) {
  current_ = folder;
  sync_selection();
}

void FilePlacesList::add_header(const QString& text) {
  auto* header = new QListWidgetItem(text.toUpper(), this);
  header->setFlags(Qt::NoItemFlags);
  QFont font = header->font();
  font.setPointSizeF(font.pointSizeF() * 0.85);
  font.setBold(true);
  font.setLetterSpacing(QFont::PercentageSpacing, 108);
  header->setFont(font);
  if (count() > 1) header->setSizeHint({0, 34});
}

void FilePlacesList::add_place(const QString& label, const QString& path, QStringView icon, Kind kind) {
  auto* item = new QListWidgetItem(lucide(icon), label, this);
  item->setData(kPathRole, path);
  item->setData(kKindRole, kind);
  item->setToolTip(QDir::toNativeSeparators(path));
}

void FilePlacesList::add_hint(const QString& text) {
  auto* item = new QListWidgetItem(text, this);
  item->setFlags(Qt::NoItemFlags);
  QFont font = item->font();
  font.setItalic(true);
  item->setFont(font);
}

void FilePlacesList::rebuild() {
  const QSignalBlocker block(this);
  clear();
  add_header(QStringLiteral("Locations"));
  if (!document_folder_.isEmpty() && QFileInfo(document_folder_).isDir())
    add_place(QStringLiteral("Current Folder"), document_folder_, u"folder-open", kLocation);
  const QString home = clean_path(QDir::homePath());
  add_place(QStringLiteral("Home"), home, u"house", kLocation);
  const std::pair<QStandardPaths::StandardLocation, QStringView> standard[] = {
      {QStandardPaths::DesktopLocation, u"monitor"},
      {QStandardPaths::DocumentsLocation, u"file-text"},
      {QStandardPaths::DownloadLocation, u"download"},
      {QStandardPaths::PicturesLocation, u"image"}};
  for (const auto& [location, icon] : standard) {
    const QString path = QStandardPaths::writableLocation(location);
    if (path.isEmpty() || !QFileInfo(path).isDir() || same_path(clean_path(path), home)) continue;
    add_place(QStandardPaths::displayName(location), clean_path(path), icon, kLocation);
  }

  std::vector<Place> drives, network;
  collect_volumes(drives, network);
  if (!drives.empty()) add_header(QStringLiteral("Drives"));
  for (const auto& drive : drives) add_place(drive.label, drive.path, drive.icon, kLocation);
  if (!network.empty()) add_header(QStringLiteral("Network"));
  for (const auto& share : network) add_place(share.label, share.path, share.icon, kLocation);

  add_header(QStringLiteral("Bookmarks"));
  const QStringList marks = bookmarks();
  if (marks.isEmpty()) add_hint(QStringLiteral("Ctrl+D bookmarks a folder"));
  for (const auto& mark : marks) add_place(folder_label(mark), mark, u"bookmark", kBookmark);

  add_header(QStringLiteral("Recent"));
  const QStringList recent = recent_folders();
  if (recent.isEmpty()) add_hint(QStringLiteral("No recent folders"));
  for (const auto& folder : recent) add_place(folder_label(folder), folder, u"history", kRecent);
  sync_selection();
}

void FilePlacesList::sync_selection() {
  const QSignalBlocker block(this);
  clearSelection();
  setCurrentItem(nullptr);
  for (int row = 0; row < count(); ++row) {
    auto* entry = item(row);
    if (same_path(entry->data(kPathRole).toString(), current_)) {
      setCurrentItem(entry);
      return;
    }
  }
}

bool FilePlacesList::bookmarked(const QString& folder) const {
  const QStringList marks = bookmarks();
  return std::any_of(marks.begin(), marks.end(), [&](const QString& mark) { return same_path(mark, folder); });
}

void FilePlacesList::toggle_bookmark(const QString& folder) {
  if (folder.isEmpty()) return;
  QStringList marks = bookmarks();
  if (bookmarked(folder)) remove_path(marks, folder);
  else marks.push_back(folder);
  QSettings().setValue(kBookmarksKey, marks);
  rebuild();
  if (bookmarks_changed) bookmarks_changed();
}

void FilePlacesList::forget_recent(const QString& path) {
  QSettings settings;
  QStringList folders = settings.value(kRecentKey).toStringList();
  remove_path(folders, path);
  settings.setValue(kRecentKey, folders);
  rebuild();
}

void FilePlacesList::remove_place(QListWidgetItem* item) {
  if (!item || !(item->flags() & Qt::ItemIsEnabled)) return;
  const QString path = item->data(kPathRole).toString();
  const int kind = item->data(kKindRole).toInt();
  if (kind == kBookmark) toggle_bookmark(path);
  else if (kind == kRecent) forget_recent(path);
}

void FilePlacesList::show_menu(QPoint at) {
  auto* item = itemAt(at);
  if (!item || !(item->flags() & Qt::ItemIsEnabled)) return;
  const QString path = item->data(kPathRole).toString();
  const int kind = item->data(kKindRole).toInt();
  QMenu menu(this);
  if (kind == kBookmark) {
    menu.addAction(lucide(u"x"), QStringLiteral("Remove Bookmark"), this, [this, path] { toggle_bookmark(path); });
  } else if (!bookmarked(path)) {
    menu.addAction(lucide(u"bookmark-plus"), QStringLiteral("Add to Bookmarks"), this,
                   [this, path] { toggle_bookmark(path); });
  }
  if (kind == kRecent) {
    menu.addAction(lucide(u"x"), QStringLiteral("Remove from Recent"), this, [this, path] { forget_recent(path); });
    menu.addAction(QStringLiteral("Clear Recent Folders"), this, [this] {
      QSettings().setValue(kRecentKey, QStringList{});
      rebuild();
    });
  }
  if (!menu.isEmpty()) menu.exec(viewport()->mapToGlobal(at));
}

void FilePlacesList::open_place(QListWidgetItem* item) {
  if (!item || !(item->flags() & Qt::ItemIsEnabled)) return;
  const QString path = item->data(kPathRole).toString();
  if (!QFileInfo(path).isDir()) {
    show_message(this, DialogTone::warning, QStringLiteral("Folder unavailable"),
                         QStringLiteral("The folder \"%1\" is no longer available.").arg(QDir::toNativeSeparators(path)));
    return;
  }
  if (navigate_requested) navigate_requested(path);
}

}  // namespace vecto::ui::windows
