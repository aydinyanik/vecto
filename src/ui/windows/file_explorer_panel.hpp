#pragma once

#include "file_browser_support.hpp"

#include <QtCore/QStringList>
#include <QtWidgets/QWidget>

#include <functional>

class QAbstractButton;
class QAbstractItemView;
class QFileSystemModel;
class QLineEdit;
class QListView;
class QSplitter;
class QStackedWidget;
class QToolButton;
class QTreeView;

namespace vecto::ui::windows {

class FileAddressBar;
class FilePlacesList;
class FileThumbnails;
class ThumbnailDelegate;

// Docked mini explorer: places on the left, the folder's files on the right in
// a details or thumbnails view. Files open through the window's document/import
// commands and can be dragged onto the canvas.
class FileExplorerPanel final : public QWidget {
 public:
  struct Callbacks {
    std::function<void(const QString& file)> open_file;
    std::function<QString()> document_path;
  };
  FileExplorerPanel(Callbacks callbacks, QWidget* parent);
  ~FileExplorerPanel() override;

  void navigate(const QString& folder, bool record = true);
  // Refreshes the "Current Folder" location after the document path changes.
  void document_changed();

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void showEvent(QShowEvent* event) override;

 private:
  void build();
  void set_thumbnail_mode(bool thumbnails);
  void set_thumbnail_side(int side);
  void step_history(int delta);
  void go_up();
  void refresh();
  void apply_filter();
  void activate(const QModelIndex& index);
  void show_item_menu(QAbstractItemView* view, QPoint at);
  void update_bookmark_button();
  QToolButton* tool_button(QStringView icon, const QString& tip);

  Callbacks callbacks_;
  file_browser::LucideFileIcons icons_;
  QFileSystemModel* model_ = nullptr;
  FileThumbnails* thumbnails_ = nullptr;
  ThumbnailDelegate* delegate_ = nullptr;
  FileAddressBar* address_ = nullptr;
  FilePlacesList* places_ = nullptr;
  QSplitter* splitter_ = nullptr;
  QStackedWidget* views_ = nullptr;
  QTreeView* details_ = nullptr;
  QListView* grid_ = nullptr;
  QLineEdit* search_ = nullptr;
  QToolButton* back_ = nullptr;
  QToolButton* forward_ = nullptr;
  QToolButton* up_ = nullptr;
  QToolButton* bookmark_ = nullptr;
  QAbstractButton* details_mode_ = nullptr;
  QAbstractButton* thumbnail_mode_ = nullptr;
  QStringList history_;
  int history_index_ = -1;
  QString current_;
  // Listed on first show: a hidden panel does no directory or icon work.
  QString pending_folder_;
  int thumbnail_side_ = 96;
};

}  // namespace vecto::ui::windows
