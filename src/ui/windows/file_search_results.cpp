#include "file_search_results.hpp"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QLocale>
#include <QtCore/QMetaObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSortFilterProxyModel>
#include <QtGui/QAbstractFileIconProvider>
#include <QtGui/QStandardItemModel>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QTreeView>
#include <QtWidgets/QVBoxLayout>

#include <chrono>
#include <cstddef>
#include <deque>

namespace vecto::ui::windows {
namespace {

// Bounds the list and the walk; a broad search from a large root refines
// faster by typing more than by scrolling thousands of rows.
constexpr int kResultLimit = 2000;
constexpr std::size_t kBatchSize = 64;
constexpr auto kBatchInterval = std::chrono::milliseconds(100);

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kDirRole = Qt::UserRole + 2;
constexpr int kSortRole = Qt::UserRole + 3;

enum Column { kNameColumn, kFolderColumn, kSizeColumn, kModifiedColumn, kColumnCount };

// Same visibility as the browser's folder model: hidden entries stay hidden.
constexpr QDir::Filters kEntryFilters = QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot;

QStandardItem* text_item(const QString& text, const QVariant& sort_key) {
  auto* item = new QStandardItem(text);
  item->setEditable(false);
  item->setData(sort_key, kSortRole);
  return item;
}

}  // namespace

FileSearchResults::FileSearchResults(const QAbstractFileIconProvider* icons, QWidget* parent)
    : QWidget(parent), icons_(icons) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(4);

  model_ = new QStandardItemModel(0, kColumnCount, this);
  model_->setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("Folder"),
                                     QStringLiteral("Size"), QStringLiteral("Date Modified")});
  auto* proxy = new QSortFilterProxyModel(this);
  proxy->setSourceModel(model_);
  proxy->setSortRole(kSortRole);

  view_ = new QTreeView(this);
  view_->setObjectName(QStringLiteral("FileBrowserFiles"));
  view_->setAccessibleName(QStringLiteral("Search results"));
  view_->setModel(proxy);
  view_->setRootIsDecorated(false);
  view_->setItemsExpandable(false);
  view_->setUniformRowHeights(true);
  view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  view_->setIconSize({16, 16});
  // No sort column keeps the walk order: nearest folders first.
  view_->header()->setSortIndicator(-1, Qt::AscendingOrder);
  view_->setSortingEnabled(true);
  view_->header()->setStretchLastSection(false);
  view_->header()->setSectionResizeMode(kNameColumn, QHeaderView::Stretch);
  view_->header()->resizeSection(kFolderColumn, 160);
  view_->header()->resizeSection(kSizeColumn, 90);
  view_->header()->resizeSection(kModifiedColumn, 150);
  layout->addWidget(view_, 1);

  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("FileBrowserSearchStatus"));
  status_->setStyleSheet(QStringLiteral("QLabel#FileBrowserSearchStatus{color:#8A8C86;padding:0 4px;}"));
  layout->addWidget(status_);
}

FileSearchResults::~FileSearchResults() { stop(); }

void FileSearchResults::stop() {
  if (!worker_.joinable()) return;
  worker_.request_stop();
  worker_.join();
}

void FileSearchResults::search(Query query) {
  stop();
  ++generation_;  // Drops batches the previous walk already queued.
  found_ = 0;
  root_ = query.root;
  model_->removeRows(0, model_->rowCount());
  update_status(true, false);
  worker_ = std::jthread([this, query = std::move(query), generation = generation_](std::stop_token stop) {
    walk(stop, query, generation);
  });
}

QString FileSearchResults::path(const QModelIndex& index) const {
  return index.siblingAtColumn(kNameColumn).data(kPathRole).toString();
}

bool FileSearchResults::is_dir(const QModelIndex& index) const {
  return index.siblingAtColumn(kNameColumn).data(kDirRole).toBool();
}

// Worker thread: touches only its own copies and posts results to the UI thread.
void FileSearchResults::walk(std::stop_token stop, Query query, int generation) {
  std::vector<QRegularExpression> wildcards;
  for (const auto& pattern : query.patterns)
    wildcards.push_back(QRegularExpression::fromWildcard(pattern, Qt::CaseInsensitive));
  // Like plain text, a wildcard needle matches anywhere in the name: mad*ness
  // finds isometric-madness.svg.
  const bool wildcard_needle = query.needle.contains(QLatin1Char('*')) || query.needle.contains(QLatin1Char('?'));
  const QRegularExpression needle_pattern = QRegularExpression::fromWildcard(
      wildcard_needle ? query.needle : QString{}, Qt::CaseInsensitive,
      QRegularExpression::NonPathWildcardConversion | QRegularExpression::UnanchoredWildcardConversion);
  const auto matches_needle = [&](const QString& name) {
    return wildcard_needle ? needle_pattern.match(name).hasMatch()
                           : name.contains(query.needle, Qt::CaseInsensitive);
  };
  const auto accepts_file = [&wildcards](const QString& name) {
    if (wildcards.empty()) return true;
    for (const auto& wildcard : wildcards) {
      if (wildcard.match(name).hasMatch()) return true;
    }
    return false;
  };

  std::deque<QString> folders{query.root};
  std::vector<QFileInfo> pending;
  auto last_post = std::chrono::steady_clock::now();
  int found = 0;

  while (!folders.empty()) {
    QDirIterator entries(folders.front(), kEntryFilters);
    folders.pop_front();
    while (entries.hasNext()) {
      if (stop.stop_requested()) return;
      const QFileInfo info = entries.nextFileInfo();
      const bool dir = info.isDir();
      // Symbolic links are listed but not entered, which also prevents cycles.
      if (dir && !info.isSymLink()) folders.push_back(info.filePath());

      if (!matches_needle(info.fileName())) continue;
      if (!dir && (query.folders_only || !accepts_file(info.fileName()))) continue;
      static_cast<void>(info.lastModified());  // Fills the metadata cache here instead of on the UI thread.
      pending.push_back(info);

      if (++found >= kResultLimit) {
        post(generation, pending, true, true);
        return;
      }
      const auto now = std::chrono::steady_clock::now();
      if (pending.size() >= kBatchSize || now - last_post >= kBatchInterval) {
        post(generation, pending, false, false);
        last_post = now;
      }
    }
  }
  post(generation, pending, true, false);
}

void FileSearchResults::post(int generation, std::vector<QFileInfo>& entries, bool done, bool truncated) {
  QMetaObject::invokeMethod(
      this,
      [this, generation, entries = std::move(entries), done, truncated] {
        receive(generation, entries, done, truncated);
      },
      Qt::QueuedConnection);
  entries.clear();
}

void FileSearchResults::receive(int generation, const std::vector<QFileInfo>& entries, bool done,
                                bool truncated) {
  if (generation != generation_) return;
  const QDir root(root_);
  const QLocale locale = QLocale::system();
  for (const auto& info : entries) {
    const bool dir = info.isDir();
    // Folders sort ahead of files by name, as in the folder listing.
    auto* name = text_item(info.fileName(),
                           (dir ? QStringLiteral("0") : QStringLiteral("1")) + info.fileName().toLower());
    name->setIcon(icons_->icon(info));
    name->setData(info.absoluteFilePath(), kPathRole);
    name->setData(dir, kDirRole);
    name->setToolTip(QDir::toNativeSeparators(info.absoluteFilePath()));

    QString folder = root.relativeFilePath(info.absolutePath());
    if (folder == QStringLiteral(".")) folder.clear();
    folder = QDir::toNativeSeparators(folder);

    const qint64 bytes = dir ? -1 : info.size();
    const QDateTime modified = info.lastModified();
    model_->appendRow({name,
                       text_item(folder, folder.toLower()),
                       text_item(dir ? QString{} : locale.formattedDataSize(bytes), bytes),
                       text_item(locale.toString(modified, QLocale::ShortFormat), modified)});
  }
  found_ += static_cast<int>(entries.size());
  update_status(!done, truncated);
}

void FileSearchResults::update_status(bool searching, bool truncated) {
  const QString count = QLocale::system().toString(found_);
  if (truncated) {
    status_->setText(QStringLiteral("Showing the first %1 matches. Type more to narrow the search.").arg(count));
  } else if (searching) {
    status_->setText(QStringLiteral("Searching subfolders… %1 found").arg(count));
  } else if (found_ == 0) {
    status_->setText(QStringLiteral("No matches in this folder or its subfolders"));
  } else {
    status_->setText(QStringLiteral("%1 %2 in this folder and its subfolders")
                         .arg(count, found_ == 1 ? QStringLiteral("match") : QStringLiteral("matches")));
  }
}

}  // namespace vecto::ui::windows
