#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtWidgets/QListWidget>

#include <functional>

namespace vecto::ui::windows {

// Sidebar shared by the file dialog and the Explorer panel: the current document
// folder, system locations, drives, network mounts, bookmarks and recent folders.
// Bookmarks and recent folders persist in the shared file-browser settings.
class FilePlacesList final : public QListWidget {
 public:
  explicit FilePlacesList(QWidget* parent);

  std::function<void(const QString& folder)> navigate_requested;
  std::function<void()> bookmarks_changed;

  // Adds a "Current Folder" location for the open document; empty hides it.
  void set_document_folder(const QString& folder);
  // Highlights the entry matching the folder shown by the owning browser.
  void set_current_folder(const QString& folder);
  void rebuild();
  bool bookmarked(const QString& folder) const;
  void toggle_bookmark(const QString& folder);

 private:
  enum Kind { kLocation, kBookmark, kRecent };
  void add_header(const QString& text);
  void add_place(const QString& label, const QString& path, QStringView icon, Kind kind);
  void add_hint(const QString& text);
  void sync_selection();
  void forget_recent(const QString& path);
  void remove_place(QListWidgetItem* item);
  void show_menu(QPoint at);
  void open_place(QListWidgetItem* item);

  QString document_folder_;
  QString current_;
};

}  // namespace vecto::ui::windows
